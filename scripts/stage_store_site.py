"""Rebuild the production Pages site without publishing code or changing OTA baselines."""
from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time

from scripts.build_canopus_store_manifest import QUARANTINED_MODULE_IDS, write_pages_bundle
from scripts.build_docs_site import build_site
from scripts.module_release import CATALOG, restore_ota
from scripts.release_ota import FULL_IMAGES, STABLE_TAG_RE, download_verified, github_assets, published_history


def fetch(url: str) -> bytes:
    return subprocess.check_output([
        "curl", "--proto", "=https", "-fsS", "--max-time", "30", "--retry", "2",
        f"{url}?verify={time.time_ns()}",
    ])


def restore_catalog(tag: str, repo: str, cache: Path, pages: Path) -> bytes | None:
    assets = {a["name"]: a for a in github_assets(tag)}
    catalog = cache / CATALOG
    download_verified(tag, assets[CATALOG], catalog)
    raw_catalog = catalog.read_bytes()
    data = json.loads(raw_catalog)
    modules = data["modules"]
    if data["schema"] != 1 or data["release_tag"] != tag or not modules:
        raise ValueError("Invalid published store manifest")
    if any(len({m[k] for m in modules}) != len(modules) for k in ("id", "filename")):
        raise ValueError("Duplicate module id or file")

    kept = [m for m in modules if m["id"] not in QUARANTINED_MODULE_IDS]
    if not kept:
        raise ValueError("Invalid published store manifest")
    quarantined_removed = len(kept) != len(modules)

    def retrieve(m):
        name = m["filename"]
        prefix = f"https://github.com/{repo}/releases/download/"
        source = m["github_url"].removeprefix(prefix).split("/")[0]
        if (not STABLE_TAG_RE.fullmatch(source)
                or not re.fullmatch(r"[a-z0-9_]+-\d+\.\d+\.\d+\.canopus", name)
                or m["pages_path"] != "modules/" + name
                or m["github_url"] != f"{prefix}{source}/{name}"):
            raise ValueError("Invalid published module path")
        dest = cache / name
        download_verified(source, {"size":m["size"], "digest":"sha256:" + m["sha256"]}, dest)
        return m, dest

    with ThreadPoolExecutor(max_workers=4) as pool:
        items = list(pool.map(retrieve, kept))
    if quarantined_removed:
        sanitized = dict(data)
        sanitized["modules"] = kept
        write_pages_bundle(pages, sanitized, items)
        return raw_catalog
    write_pages_bundle(pages, data, items)
    shutil.copyfile(catalog, pages / "manifest.json")
    return None


def compare_live(
    pages: Path,
    url: str,
    *,
    deployed: bool,
    prior_manifest: bytes | None = None,
) -> None:
    paths = ["manifest.json", "ota/manifest.json"]
    if deployed:
        paths += ["feedback/index.html"]
    for path in paths:
        route = path.removesuffix("index.html")
        live = fetch(f"{url}/{route}")
        expected = (pages / path).read_bytes()
        if live != expected:
            if not deployed and path == "manifest.json" and prior_manifest is not None and live == prior_manifest:
                continue
            raise ValueError(f"Live {path} differs from staged site")


def stage(pages: Path, url: str, repo: str) -> None:
    versions = published_history("")
    tag = next(iter(versions))
    firmware = next(t for t, names in versions.items() if FULL_IMAGES <= names)
    if CATALOG not in versions[tag]:
        raise ValueError("Latest release is missing the store catalog")
    pages.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory() as tmp:
        prior_manifest = restore_catalog(tag, repo, Path(tmp), pages)
    restore_ota(firmware, url, pages / "ota")
    build_site(Path.cwd(), pages, repo, firmware, firmware_assets=versions[firmware])
    # Block a stale checkout, missing release, or a site that is ahead of GitHub.
    compare_live(pages, url, deployed=False, prior_manifest=prior_manifest)
    print(f"Verified store {tag} and firmware {firmware} against production")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--pages", type=Path, required=True)
    p.add_argument("--url", required=True)
    p.add_argument("--repo", required=True)
    p.add_argument("--verify-deployment", action="store_true")
    args = p.parse_args()
    base = args.url.rstrip("/")
    if args.verify_deployment:
        for attempt in range(12):
            try:
                compare_live(args.pages, base, deployed=True)
                print("Production feedback page and both catalogs verified")
                break
            except (ValueError, subprocess.CalledProcessError):
                if attempt == 11:
                    raise
                time.sleep(5)
    else:
        stage(args.pages, base, args.repo)
