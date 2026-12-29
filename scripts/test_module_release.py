"""Regression tests for independent store and firmware releases. No network required."""
import hashlib
import json
import re
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from scripts import module_release as release


class Routing(unittest.TestCase):
    def test_private_lab_does_not_trigger_firmware(self):
        files = ["ephemeris_lab/worker.mjs", ".github/workflows/ephemeris-lab.yml"]
        self.assertEqual(release.changed_modules(files), [])
        self.assertEqual(release.changed_modules(files + [
            "canopus/modules/o65m-core-o65m/core_eph_local.h"]), ["o65m-core-o65m"])

    def test_module_update_with_tests_and_docs(self):
        files = [
            "canopus/modules/o65m-core-o65m/Canopus.toml",
            "canopus/modules/o65m-core-o65m/core_settings.inc.c",
            "canopus/modules/sleep-h4-o65m/src/sleep_h4.c",
            "canopus/modules/music-player-o65m/music_player.c",
            "README.md", "docs/USER_GUIDE.md", "scripts/test_music_sleep.c",
            ".github/workflows/module-regressions.yml", ".github/workflows/build-release.yml",
        ]
        self.assertEqual(release.changed_modules(files),
                         ["music-player-o65m", "o65m-core-o65m", "sleep-h4-o65m"])
        for path in ["scripts/build_hybrid_private.py", "tools/o65m-pack/src/main.rs",
                     "canopus_store/src/manifest.json",
                     "debug_bridge/cpc_boot_init.c", "new/unknown"]:
            with self.subTest(path=path):
                self.assertIsNone(release.changed_modules(files + [path]))
        self.assertEqual(release.changed_modules([
            "README.md", "canopus_store/README.md", "hrv_quickapp/test/hrv_dsp.test.mjs",
            "scripts/test_core_settings.c", "rec_export_server/test_rec_server.py",
        ]), [])

    def test_modules_follow_shared_headers_and_distinguish_same_basename(self):
        cases = {
            "o65m-core-o65m/o65m_motion_vg.h": ["music-player-o65m", "o65m-core-o65m", "video-player-o65m"],
            "motion-vg-o65m/o65m_motion_vg.h": ["sleep-h4-o65m"],
            "h4_health_ui.h": ["breath-h4-o65m", "pressure-h4-o65m", "sleep-h4-o65m"],
            "o65m-core-o65m/core_settings.inc.c": ["o65m-core-o65m"],
        }
        for path, expected in cases.items():
            with self.subTest(path=path):
                self.assertEqual(release.changed_modules(["canopus/modules/" + path]), expected)

    def test_transitive_includes_and_cycles(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            base = root / "canopus/modules"
            source = base / "video-player-o65m/player.c"
            source.parent.mkdir(parents=True)
            source.write_text('#include "../a.h"')
            (base / "a.h").write_text('# include "b.h"')
            (base / "b.h").write_text('#include "a.h"')
            self.assertEqual(release.module_consumers(root)["canopus/modules/b.h"], {"video-player-o65m"})

    @patch("scripts.module_release.published_history")
    @patch("scripts.module_release.subprocess.check_output")
    def test_verify_only_push_vs_complete_tag_range(self, diff, history):
        before = "1" * 40
        diff.return_value = "docs/USER_GUIDE.md\0scripts/test_module_release.py\0"
        self.assertEqual(release.plan("", False, before)["mode"], "verify")
        self.assertEqual(diff.call_args.args[0][-2:], [before, "HEAD"])
        history.assert_not_called()
        history.return_value = {"v2.7.1": release.FULL_IMAGES | {release.CATALOG}}
        self.assertEqual(release.plan("v2.7.2", False, before)["mode"], "verify")
        diff.return_value += "canopus/modules/sleep-h4-o65m/Canopus.toml\0"
        self.assertEqual(release.plan("v2.7.2", False, before)["mode"], "modules")
        self.assertEqual(diff.call_args.args[0][-2:], ["v2.7.1", "HEAD"])
        diff.return_value += "assets/new.bin\0"
        self.assertEqual(release.plan("v2.7.2", False, before)["mode"], "firmware")

    def test_workflow_only_push_still_checks_firmware_inputs(self):
        before = "1" * 40
        original = Path(release.WORKFLOW).read_text()
        for old, expected in [(original, "verify"),
                              (original.replace("--preinstall-module", "--other-flag"), "firmware")]:
            with self.subTest(mode=expected), patch.object(
                    release.subprocess, "check_output", side_effect=[release.WORKFLOW + "\0", old]), patch.object(
                        release, "published_history", return_value={}):
                self.assertEqual(release.plan("", False, before)["mode"], expected)

    def test_workflow_gates(self):
        import yaml

        jobs = yaml.safe_load(Path(release.WORKFLOW).read_text())["jobs"]
        for job in ("build-rpk", "build-store-rpk", "build-debug-rpk"):
            self.assertEqual(jobs[job]["if"], "needs.plan.outputs.mode == 'firmware'")
        self.assertIn("build-rpk", jobs["build-firmware"]["needs"])
        self.assertIn("build-firmware", jobs["build-docker"]["needs"])
        self.assertEqual(jobs["build-canopus-module"]["if"],
                         "needs.plan.outputs.mode == 'modules' || needs.plan.outputs.mode == 'firmware'")
        publish = jobs["publish-modules"]
        self.assertEqual(publish["if"], "needs.plan.outputs.mode == 'modules' && needs.plan.outputs.tag != ''")
        create = next(step for step in publish["steps"] if "gh release create" in step.get("run", ""))
        self.assertEqual(create["if"], "steps.stage.outputs.resume == 'false'")
        self.assertNotIn("--clobber", create["run"])

    def test_firmware_flags_cannot_be_hidden_by_workflow_changes(self):
        workflow = Path(release.WORKFLOW).read_text()
        altered = workflow.replace("--preinstall-module", "--changed-module")
        self.assertNotEqual(release.firmware_recipe(workflow), release.firmware_recipe(altered))
        altered_module = workflow.replace("CANOPUS_WERROR=1", "CANOPUS_WERROR=0")
        self.assertNotEqual(release.firmware_recipe(workflow), release.firmware_recipe(altered_module))
        altered_target = workflow.replace("thumbv8m.main-none-eabi", "thumbv7em-none-eabi")
        self.assertNotEqual(release.firmware_recipe(workflow), release.firmware_recipe(altered_target))

    def test_selective_canopus_build_covers_all_modules_and_valid_bash(self):
        import yaml

        steps = yaml.safe_load(Path(release.WORKFLOW).read_text())["jobs"]["build-canopus-module"]["steps"]
        rust = next(s for s in steps if s.get("name") == "Install Rust toolchain")
        self.assertEqual(rust.get("if"), release.RUST_TOOLCHAIN_IF)
        build = next(s for s in steps if s.get("name", "").startswith("Build canopus-cli"))
        self.assertEqual(build.get("env"), release.SELECTIVE_BUILD_ENV)
        guards = set(re.findall(r"^if should_build ([a-z0-9_]+); then$", build["run"], flags=re.MULTILINE))
        self.assertEqual(guards, set(release.MODULES.values()))
        # Every symbol copy must remain outside selective guards so cross-module symbols stay available.
        self.assertIn("cp canopus/modules/video-player-o65m/symbols/*.json", build["run"])
        self.assertIn("cp canopus/modules/o65m-core-o65m/symbols/*.json", build["run"])
        self.assertIn("cp canopus/modules/audio-probe-o65m/symbols/*.json", build["run"])
        subprocess.run(["bash", "-n"], input=build["run"], text=True, check=True)

    @patch("scripts.module_release.published_history")
    @patch("scripts.module_release.subprocess.check_output")
    def test_consecutive_releases_and_manual_override(self, diff, history):
        history.return_value = {
            "v2.7.3": {release.CATALOG}, "v2.7.2": {release.CATALOG},
            "v2.7.1": release.FULL_IMAGES | {release.CATALOG},
        }
        diff.return_value = "canopus/modules/o65m-core-o65m/Canopus.toml\0"
        self.assertEqual(release.plan("v2.7.4", False), dict(
            previous="v2.7.3", firmware="v2.7.1", mode="modules", changed="o65m_core"))
        self.assertEqual(diff.call_args.args[0][-2:], ["v2.7.3", "HEAD"])
        self.assertEqual(release.plan("", False)["mode"], "modules")
        self.assertEqual(release.plan("v2.7.4", True)["mode"], "firmware")
        self.assertEqual(release.plan("v2.7.4-rc", False)["mode"], "firmware")
        history.return_value = {"v2.7.3": {release.CATALOG}}
        self.assertEqual(release.plan("v2.7.4", False)["mode"], "firmware")


class Publication(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.pages = self.root / "pages"
        self.out = self.root / "release"
        self.original = b"original"
        self.package = "3.110.078_o65m_os4_code_slim.zip"
        self.files = {self.package: self.original}
        self.digest = hashlib.sha256(self.original).hexdigest()
        self.ota = dict(schema=1, release_tag="v2.7.1", github_only=[], packages=[
            dict(name=self.package, sha256=self.digest, size=len(self.original))])
        self.files[release.OTA_SNAPSHOT] = json.dumps(self.ota).encode()

        def download(tag, asset, dest):
            data = self.files[dest.name]
            self.assertEqual("sha256:" + hashlib.sha256(data).hexdigest(), asset["digest"])
            self.assertEqual(len(data), asset["size"])
            dest.write_bytes(data)

        def assets(tag):
            return [dict(name=k, size=len(v), digest="sha256:" + hashlib.sha256(v).hexdigest())
                    for k, v in self.files.items()]

        for name, fake in [("github_assets", assets), ("download_verified", download)]:
            mock = patch.object(release, name, side_effect=fake)
            self.addCleanup(mock.stop)
            setattr(self, name, mock.start())

    def stage(self, version_code=2, quarantined=False):
        url = "https://github.com/org/repo/releases/download/v2.7.1/music_player-1.0.0.canopus"
        self.files["music_player-1.0.0.canopus"] = self.original
        old = dict(schema=1, target="watch", release_tag="v2.7.2", modules=[
            dict(id="music_player", version="1.0.0", version_code=1, size=len(self.original),
                 filename="music_player-1.0.0.canopus", sha256=self.digest, github_url=url),
            dict(id="sleep_h4", version="2.0.0", version_code=1)])
        if quarantined:
            old["modules"].append(dict(id="vib_player", version="1.2.0", version_code=27))
        self.files[release.CATALOG] = json.dumps(old).encode()
        new = dict(schema=1, target="watch", release_tag="v2.7.3", modules=[
            dict(id="sleep_h4", version="2.0.1", version_code=version_code,
                 filename="sleep_h4-2.0.1.canopus"),
            dict(old["modules"][0], sha256="rebuilt", github_url="wrong")])
        items = [(item, self.root / item["filename"]) for item in new["modules"]]
        for _, path in items:
            path.write_bytes(b"rebuilt")
        cache = self.root / "cache"
        cache.mkdir()
        with patch.object(release, "build_manifest", return_value=(new, items)):
            release.stage_catalog("v2.7.3", "v2.7.2", {"sleep_h4"}, "org/repo", "",
                                  self.root, self.out, self.pages, cache)

    def test_only_changed_assets_but_complete_store(self):
        self.stage()
        self.assertEqual({p.name for p in self.out.iterdir()}, {release.CATALOG, "sleep_h4-2.0.1.canopus"})
        store = json.loads((self.pages / "manifest.json").read_bytes())
        self.assertEqual(store, json.loads((self.out / release.CATALOG).read_bytes()))
        self.assertEqual(len(store["modules"]), 2)
        item = store["modules"][1]
        self.assertIn("/v2.7.1/", item["github_url"])
        self.assertEqual((self.pages / "modules" / item["filename"]).read_bytes(), self.original)
        self.assertEqual(item["sha256"], self.digest)
        self.assertEqual(self.download_verified.call_args.args[0], "v2.7.1")

    def test_selective_release_drops_quarantined_prior_package(self):
        self.stage(quarantined=True)
        catalog = json.loads((self.out / release.CATALOG).read_bytes())
        self.assertEqual({m["id"] for m in catalog["modules"]}, {"music_player", "sleep_h4"})

    def test_stale_version_code_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "version_code"):
            self.stage(version_code=1)

    def test_resume_only_for_current_release_and_matching_commit(self):
        for remote, current, latest, expected in [
            ("abc", "abc", "v2.7.2", False),
            ("abc", "abc", "v2.7.3", True),
            ("abc", "abc", "v2.7.4", None),
            ("abc", "moved", "v2.7.3", None),
        ]:
            with self.subTest(latest=latest, current=current), patch.object(
                    release.subprocess, "check_output", side_effect=[remote, current, latest]):
                if expected is None:
                    with self.assertRaises(ValueError):
                        release.should_resume("v2.7.3", "v2.7.2")
                else:
                    self.assertIs(release.should_resume("v2.7.3", "v2.7.2"), expected)

    def resume(self, *, corrupt=False, extra=False):
        # Simulate GitHub succeeding before the first Pages deploy fails.
        changed = "sleep_h4-2.0.1.canopus"
        entry = dict(id="sleep_h4", filename=changed, version="2.0.1", version_code=2,
                     size=len(self.original), sha256=self.digest, pages_path=f"modules/{changed}",
                     github_url=f"https://github.com/org/repo/releases/download/v2.7.3/{changed}")
        published = dict(schema=1, target="watch", release_tag="v2.7.3", updated_at="original", modules=[entry])
        self.files = {release.CATALOG: json.dumps(published).encode(), "SHA256SUMS.txt": b"",
                      changed: b"tampered" if corrupt else self.original}
        if extra:
            self.files["firmware.zip"] = b"unexpected"
        binary = self.root / changed
        binary.write_bytes(b"different rebuild")
        item = dict(entry, sha256="different")
        rebuilt = dict(published, updated_at="rebuilt", modules=[item])
        cache = self.root / "cache"
        cache.mkdir()
        with patch.object(release, "build_manifest", return_value=(rebuilt, [(item, binary)])):
            release.stage_catalog("v2.7.3", "v2.7.2", {"sleep_h4"}, "org/repo", "",
                                  self.root, self.out, self.pages, cache, resume=True)
        self.assertFalse(self.out.exists())
        self.assertEqual(json.loads((self.pages / "manifest.json").read_bytes()), published)
        self.assertEqual((self.pages / entry["pages_path"]).read_bytes(), self.original)

    def test_resume_uses_published_bytes_even_when_rebuild_differs(self):
        self.resume()

    def test_resume_rejects_corrupt_asset(self):
        with self.assertRaisesRegex(ValueError, "conflicts"):
            self.resume(corrupt=True)

    def test_resume_rejects_non_module_release(self):
        with self.assertRaisesRegex(ValueError, "Existing release"):
            self.resume(extra=True)

    def test_selective_builds_stage_without_rebuilding_unchanged_modules(self):
        repo_root = self.root / "repo"
        for folder, mod_id, ver, code in [
            ("music-player-o65m", "music_player", "1.3.4", 9),
            ("sleep-h4-o65m", "sleep_h4", "2.2.3", 12),
        ]:
            toml_path = repo_root / "canopus" / "modules" / folder / "Canopus.toml"
            toml_path.parent.mkdir(parents=True)
            toml_path.write_text(
                f'[module]\nid = "{mod_id}"\nversion = "{ver}"\nversion_code = {code}\ndescription = "test"\n'
            )

        music_url = "https://github.com/org/repo/releases/download/v2.7.1/music_player-1.3.4.canopus"
        self.files["music_player-1.3.4.canopus"] = self.original
        old = dict(
            schema=1, target="redmi-watch-5-esim-3.110.078", release_tag="v2.7.1",
            modules=[
                dict(id="music_player", version="1.3.4", version_code=9, size=len(self.original),
                     filename="music_player-1.3.4.canopus", sha256=self.digest,
                     pages_path="modules/music_player-1.3.4.canopus", github_url=music_url),
                dict(id="sleep_h4", version="2.2.2", version_code=11, size=len(self.original),
                     filename="sleep_h4-2.2.2.canopus", sha256=self.digest,
                     pages_path="modules/sleep_h4-2.2.2.canopus",
                     github_url="https://github.com/org/repo/releases/download/v2.7.1/sleep_h4-2.2.2.canopus"),
            ],
        )
        self.files[release.CATALOG] = json.dumps(old).encode()

        builds = self.root / "selective_builds"
        builds.mkdir()
        new_sleep = b"new-sleep-package"
        (builds / "sleep_h4-2.2.3.canopus").write_bytes(new_sleep)
        cache = self.root / "selective_cache"
        cache.mkdir()

        updates = release.stage_catalog(
            "v2.7.2", "v2.7.1", {"sleep_h4"}, "org/repo", "https://example.pages.dev",
            builds, self.out, self.pages, cache, repo_root=repo_root,
        )
        self.assertEqual(updates, ["- `sleep_h4` → `2.2.3`"])
        self.assertEqual({p.name for p in self.out.iterdir()}, {release.CATALOG, "sleep_h4-2.2.3.canopus"})
        store = json.loads((self.pages / "manifest.json").read_bytes())
        by_id = {m["id"]: m for m in store["modules"]}
        self.assertEqual(set(by_id), {"music_player", "sleep_h4"})
        self.assertEqual(by_id["music_player"]["github_url"], music_url)
        self.assertEqual(by_id["music_player"]["sha256"], self.digest)
        self.assertEqual((self.pages / "modules" / "music_player-1.3.4.canopus").read_bytes(), self.original)
        self.assertEqual((self.pages / "modules" / "sleep_h4-2.2.3.canopus").read_bytes(), new_sleep)

        # Missing changed build fails fast.
        empty_builds = self.root / "empty_builds"
        empty_builds.mkdir()
        cache2 = self.root / "cache2"
        cache2.mkdir()
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            release.stage_catalog(
                "v2.7.2", "v2.7.1", {"sleep_h4"}, "org/repo", "https://example.pages.dev",
                empty_builds, self.root / "rel2", self.root / "pages2", cache2,
                repo_root=repo_root,
            )

        # Resume succeeds even with an empty builds directory.
        published = json.loads((self.out / release.CATALOG).read_bytes())
        v272_files = {
            release.CATALOG: (self.out / release.CATALOG).read_bytes(),
            "SHA256SUMS.txt": b"",
            "sleep_h4-2.2.3.canopus": new_sleep,
        }
        self.files = dict(v272_files, **{"music_player-1.3.4.canopus": self.original})
        resume_pages = self.root / "resume_pages"
        resume_cache = self.root / "resume_cache"
        resume_cache.mkdir()
        with patch.object(
            release, "github_assets",
            side_effect=lambda _t: [
                dict(name=k, size=len(v), digest="sha256:" + hashlib.sha256(v).hexdigest())
                for k, v in v272_files.items()
            ],
        ):
            release.stage_catalog(
                "v2.7.2", "v2.7.1", {"sleep_h4"}, "org/repo", "https://example.pages.dev",
                empty_builds, self.root / "resume_rel", resume_pages, resume_cache,
                resume=True, repo_root=repo_root,
            )
        self.assertEqual(json.loads((resume_pages / "manifest.json").read_bytes()), published)
        self.assertEqual((resume_pages / "modules" / "sleep_h4-2.2.3.canopus").read_bytes(), new_sleep)

        # Bumping an unchanged module's version_code without rebuilding it is rejected.
        (repo_root / "canopus" / "modules" / "music-player-o65m" / "Canopus.toml").write_text(
            '[module]\nid = "music_player"\nversion = "1.3.4"\nversion_code = 10\ndescription = "test"\n'
        )
        self.files[release.CATALOG] = json.dumps(old).encode()
        cache3 = self.root / "cache3"
        cache3.mkdir()
        with self.assertRaisesRegex(ValueError, "Unexpected version change"):
            release.stage_catalog(
                "v2.7.2", "v2.7.1", {"sleep_h4"}, "org/repo", "https://example.pages.dev",
                builds, self.root / "rel3", self.root / "pages3", cache3, repo_root=repo_root,
            )

    def test_ota_snapshot_round_trip(self):
        release.restore_ota("v2.7.1", "", self.pages)
        self.assertEqual((self.pages / "manifest.json").read_bytes(), self.files[release.OTA_SNAPSHOT])
        self.assertEqual((self.pages / self.package).read_bytes(), self.original)

    def test_wrong_ota_tag_or_missing_assets_abort_deploy(self):
        with self.assertRaisesRegex(ValueError, "manifest"):
            release.restore_ota("v2.7.2", "", self.pages)
        del self.files[self.package]
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            release.restore_ota("v2.7.1", "", self.root / "missing")


if __name__ == "__main__":
    unittest.main()
