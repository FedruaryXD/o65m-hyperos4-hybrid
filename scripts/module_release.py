"""Route versioned Canopus updates separately from firmware and preserve both catalogs."""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import tempfile
import tomllib
from pathlib import Path

from scripts.build_canopus_store_manifest import build_manifest, write_pages_bundle
from scripts.generate_release_notes import PUBLISHED_MODULE_DIRS
from scripts.release_ota import (
    FULL_IMAGES, STABLE_TAG_RE, download_verified, github_assets, published_history,
)

MODULES = dict(PUBLISHED_MODULE_DIRS)
WORKFLOW = ".github/workflows/build-release.yml"
CATALOG = "canopus_manifest.json"
OTA_SNAPSHOT = "firmware_ota.json"
# Release plumbing, docs and host tests do not ship on the watch. Everything
# else outside a module (including shared headers and QuickApps) defaults to full.
AUXILIARY = {
    "README.md", "AGENTS.md", ".github/workflows/module-regressions.yml",
    WORKFLOW, "scripts/module_release.py",
    "scripts/release_ota.py", "scripts/generate_release_notes.py", "scripts/build_docs_site.py",
}


def changed_modules(paths: list[str]) -> list[str]:
    folders = set()
    for path in paths:
        if path in AUXILIARY or path.startswith(("docs/", "scripts/test_")):
            continue
        match = re.fullmatch(r"canopus/modules/([a-z0-9-]+-o65m)/.+", path)
        if not match or match[1] not in MODULES:
            return []
        if not path.endswith(".md"):
            folders.add(match[1])
    return sorted(folders)


def firmware_recipe(workflow: str) -> list[dict]:
    """Only allow CI changes alongside modules if the firmware build inputs stay intact."""
    import yaml

    jobs = yaml.safe_load(workflow)["jobs"]
    recipe = []
    for job in ("build-firmware", "build-rpk", "build-store-rpk", "build-debug-rpk", "build-canopus-module"):
        recipe.append({"job": job, "env": jobs[job].get("env"), "runner": jobs[job]["runs-on"]})
        steps = jobs[job]["steps"]
        for step in steps:
            name = step.get("name", "")
            if name.startswith("Build one incremental OTA"):
                break  # packaging, release notes, and deployment follow image creation
            if name.startswith(("Resolve firmware tag", "Test module settings", "Upload Canopus Supervisor")):
                continue
            if name.startswith("Reuse the signed HRV"):
                step["env"].pop("TAG", None)
            if name.startswith("Build canopus-cli"):
                # Ignore only the conditional around the existing Supervisor build.
                step["run"] = re.sub(
                    r'^if \[\[ "\$\{\{ needs.plan.outputs.modules_only \}\}" == false \]\]; then\n'
                    r'((?:  .*\n)+)fi\n',
                    lambda m: re.sub("^  ", "", m[1], flags=re.MULTILINE),
                    step["run"], flags=re.MULTILINE,
                )
            recipe.append(step)
    return recipe


def plan(tag: str, force: bool) -> dict[str, str]:
    history = published_history(tag)
    previous = next(iter(history), "")
    firmware = next((t for t, names in history.items() if FULL_IMAGES <= names), "")
    result = dict(previous=previous, firmware=firmware, modules_only="false", changed="")
    if (force or not firmware or CATALOG not in history[previous]
            or (tag and not STABLE_TAG_RE.fullmatch(tag))):
        return result

    # Include every commit since the last publication, even across squash merges.
    paths = subprocess.check_output(
        ["git", "diff", "--name-only", "--no-renames", "-z", previous, "HEAD"], text=True
    ).split("\0")
    folders = changed_modules([p for p in paths if p])
    if folders and WORKFLOW in paths:
        old = subprocess.check_output(["git", "show", f"{previous}:{WORKFLOW}"], text=True)
        if firmware_recipe(old) != firmware_recipe(Path(WORKFLOW).read_text()):
            return result
    ids = []
    for folder in folders:
        path = Path("canopus/modules") / folder / "Canopus.toml"
        if not path.is_file():
            return result
        mod = tomllib.loads(path.read_text())["module"]
        if mod["id"] != MODULES[folder]:
            raise ValueError(f"Invalid module ID in {path}")
        ids.append(mod["id"])
    if ids:
        result.update(modules_only="true", changed=",".join(ids))
    return result


def restore_ota(firmware: str, pages_url: str, out: Path) -> None:
    """Pages deployments replace the whole site. Preserve the last real OTA verbatim."""
    assets = {a["name"]: a for a in github_assets(firmware)}
    out.mkdir(parents=True)
    manifest = out / "manifest.json"
    if OTA_SNAPSHOT in assets:
        snapshot = out / OTA_SNAPSHOT
        download_verified(firmware, assets[OTA_SNAPSHOT], snapshot)
        snapshot.rename(manifest)
    else:
        # Bootstrap from the live site for firmware published before snapshots.
        subprocess.run(["curl", "-fsSL", "--max-time", "30", "--retry", "2",
                        "-o", str(manifest), pages_url.rstrip("/") + "/ota/manifest.json"], check=True)
    data = json.loads(manifest.read_bytes())
    if data["schema"] != 1 or data["release_tag"] != firmware:
        raise ValueError(f"Expected OTA manifest for {firmware}")
    packages = data["packages"] + data["github_only"]
    expected = {name for name in assets if name.endswith(("_slim.zip", "_ddelta.zip"))}
    if len(packages) != len(expected) or {p["name"] for p in packages} != expected:
        raise ValueError("Incomplete prior OTA catalog")
    for pkg in packages:
        name = pkg["name"]
        asset = assets[name]
        if (not re.fullmatch(r"[A-Za-z0-9._-]+", name) or asset["size"] != pkg["size"]
                or asset["digest"] != "sha256:" + pkg["sha256"]):
            raise ValueError(f"Invalid prior OTA asset: {name}")
        if pkg in data["packages"]:
            download_verified(firmware, asset, out / name)


def stage_catalog(tag: str, previous: str, changed: set[str], repo: str, pages_url: str,
                  builds: Path, release: Path, pages: Path, cache: Path) -> list[str]:
    """Publish only changed files. Preserve byte identity and original URLs for all others."""
    asset = next(a for a in github_assets(previous) if a["name"] == CATALOG)
    download_verified(previous, asset, cache / CATALOG)
    old = json.loads((cache / CATALOG).read_bytes())
    manifest, items = build_manifest(Path("."), builds, tag, repo, pages_url)
    if old["release_tag"] != previous or old["schema"] != 1 or old["target"] != manifest["target"]:
        raise ValueError("Unexpected previous module catalog")
    prior = {m["id"]: m for m in old["modules"]}
    ids = {m["id"] for m, _ in items}
    if not changed or ids != prior.keys() | changed or len(items) != len(ids):
        raise ValueError("Incomplete or unexpected set of module builds")

    release.mkdir()
    sources = []
    updates = []
    for item, binary in items:
        mid = item["id"]
        before = prior.get(mid)
        if mid in changed:
            if before and (item["version_code"] <= before["version_code"]
                           or item["version"] == before["version"]):
                raise ValueError(f"{mid}: bump both version and version_code before releasing")
            shutil.copy2(binary, release / binary.name)
            updates.append(f"- `{mid}` → `{item['version']}`")
        else:
            if any(before[k] != item[k] for k in ("version", "version_code", "filename")):
                raise ValueError(f"Unexpected version change for {mid}")
            # A rebuild of the same version can have different bytes. Carry the
            # original tag across any number of intervening module releases.
            prefix = f"https://github.com/{repo}/releases/download/"
            url = before["github_url"]
            source = url.removeprefix(prefix).split("/")[0]
            if (not STABLE_TAG_RE.fullmatch(source) or url != f"{prefix}{source}/{binary.name}"
                    or not re.fullmatch(r"[a-z0-9_]+-\d+\.\d+\.\d+\.canopus", binary.name)):
                raise ValueError(f"Invalid module source for {mid}")
            for key in ("size", "sha256", "github_url"):
                item[key] = before[key]
            binary = cache / binary.name
            download_verified(source, {"digest": "sha256:" + item["sha256"], "size": item["size"]}, binary)
        sources.append((item, binary))
    write_pages_bundle(pages, manifest, sources)
    (release / CATALOG).write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n")
    return updates


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["plan", "stage"])
    parser.add_argument("--tag", default="")
    parser.add_argument("--force-firmware", action="store_true")
    args = parser.parse_args()
    if args.command == "plan":
        result = plan(args.tag, args.force_firmware)
        print(result)
        if "GITHUB_OUTPUT" in os.environ:
            with open(os.environ["GITHUB_OUTPUT"], "a") as f:
                for k, v in result.items():
                    print(f"{k}={v}", file=f)
        return

    repo, url = os.environ["GITHUB_REPOSITORY"], os.environ["PAGES_BASE_URL"]
    previous, firmware = os.environ["PREVIOUS"], os.environ["FIRMWARE"]
    pages = Path("pages_dist")
    with tempfile.TemporaryDirectory() as tmp:
        updates = stage_catalog(args.tag, previous, set(os.environ["CHANGED"].split(",")), repo, url,
                                Path("out_canopus"), Path("release_assets"), pages, Path(tmp))
    if os.environ.get("DEPLOY_PAGES") == "true":
        restore_ota(firmware, url, pages / "ota")
    Path("release_notes.md").write_text(
        f"## Canopus 模块更新 · {args.tag}\n\n已安装 Canopus 的用户直接在模块商店更新即可，无需刷机。\n\n"
        + "\n".join(updates)
        + f"\n\n本次不发布全量包或 Slim，不改变固件版本及代码、资源基线。"
          f"首次刷机请下载 [固件 {firmware}](https://github.com/{repo}/releases/tag/{firmware})。\n"
    )


if __name__ == "__main__":
    main()
