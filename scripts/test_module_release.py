"""Regression tests for independent store and firmware releases. No network required."""
import hashlib
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from scripts import module_release as release


class Routing(unittest.TestCase):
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
                     "canopus/modules/h4_health_ui.h", "canopus_store/src/manifest.json",
                     "debug_bridge/cpc_boot_init.c", "new/unknown"]:
            with self.subTest(path=path):
                self.assertFalse(release.changed_modules(files + [path]))
        self.assertFalse(release.changed_modules(["README.md"]))

    def test_firmware_flags_cannot_be_hidden_by_workflow_changes(self):
        workflow = Path(release.WORKFLOW).read_text()
        altered = workflow.replace("--preinstall-module", "--changed-module")
        self.assertNotEqual(release.firmware_recipe(workflow), release.firmware_recipe(altered))

    @patch("scripts.module_release.published_history")
    @patch("scripts.module_release.subprocess.check_output")
    def test_consecutive_releases_and_manual_override(self, diff, history):
        history.return_value = {
            "v2.7.3": {release.CATALOG}, "v2.7.2": {release.CATALOG},
            "v2.7.1": release.FULL_IMAGES | {release.CATALOG},
        }
        diff.return_value = "canopus/modules/o65m-core-o65m/Canopus.toml\0"
        self.assertEqual(release.plan("v2.7.4", False), dict(
            previous="v2.7.3", firmware="v2.7.1", modules_only="true", changed="o65m_core"))
        self.assertEqual(diff.call_args.args[0][-2:], ["v2.7.3", "HEAD"])
        self.assertEqual(release.plan("", False)["modules_only"], "true")
        self.assertEqual(release.plan("v2.7.4", True)["modules_only"], "false")
        self.assertEqual(release.plan("v2.7.4-rc", False)["modules_only"], "false")
        history.return_value = {"v2.7.3": {release.CATALOG}}
        self.assertEqual(release.plan("v2.7.4", False)["modules_only"], "false")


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

    def stage(self, version_code=2):
        url = "https://github.com/org/repo/releases/download/v2.7.1/music_player-1.0.0.canopus"
        self.files["music_player-1.0.0.canopus"] = self.original
        old = dict(schema=1, target="watch", release_tag="v2.7.2", modules=[
            dict(id="music_player", version="1.0.0", version_code=1, size=len(self.original),
                 filename="music_player-1.0.0.canopus", sha256=self.digest, github_url=url),
            dict(id="sleep_h4", version="2.0.0", version_code=1)])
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

    def test_stale_version_code_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "version_code"):
            self.stage(version_code=1)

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
