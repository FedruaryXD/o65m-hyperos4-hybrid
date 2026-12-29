import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from scripts import stage_store_site as site
from scripts.module_release import changed_modules


class ProductionSite(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.pages = self.root/"out"
        self.repo = "owner/project"
        self.url = "https://example.invalid"
        self.mod = dict(id="rec_export", filename="rec_export-1.7.6.canopus", size=3,
                        sha256="a"*64, pages_path="modules/rec_export-1.7.6.canopus",
                        github_url=f"https://github.com/{self.repo}/releases/download/v1.0.0/rec_export-1.7.6.canopus")
        self.manifest = dict(schema=1, release_tag="v1.0.1", modules=[self.mod])

    @patch.object(site,"github_assets",return_value=[{"name":site.CATALOG}])
    @patch.object(site,"download_verified")
    def test_preserves_old_module_source_and_exact_bytes(self, download, assets):
        data = json.dumps(self.manifest).encode()
        def store(tag, metadata, dest):
            dest.write_bytes(data if dest.name == site.CATALOG else b"abc")
        download.side_effect = store
        site.restore_catalog("v1.0.1",self.repo,self.root,self.pages)
        self.assertEqual((self.pages/"manifest.json").read_bytes(),data)
        self.assertEqual((self.pages/self.mod["pages_path"]).read_bytes(), b"abc")
        self.assertEqual(download.call_args.args[:2],("v1.0.0",{"size":3, "digest":"sha256:"+"a"*64}))

    @patch.object(site,"github_assets",return_value=[{"name":site.CATALOG}])
    @patch.object(site,"download_verified")
    def test_reject_wrong_tag_unsafe_path_and_duplicate(self, download, assets):
        download.side_effect = lambda tag, meta, dest: dest.write_text(json.dumps(self.manifest))
        for mods in ([], [self.mod,self.mod], [dict(self.mod, filename="../bad")],
                     [dict(self.mod, github_url="https://example.invalid/a")]):
            self.manifest["modules"] = mods
            with self.assertRaises(ValueError):
                site.restore_catalog("v1.0.1",self.repo,self.root,self.pages)
        self.manifest["modules"] = [self.mod]
        with self.assertRaises(ValueError):
            site.restore_catalog("v2.0.0",self.repo,self.root,self.pages)

    @patch.object(site,"fetch")
    def test_gate_old_and_new_versions(self, fetch):
        for path, body in (("manifest.json",b"store"), ("ota/manifest.json",b"ota"),
                           ("feedback/index.html",b"new")):
            out = self.pages/path
            out.parent.mkdir(exist_ok=True,parents=True)
            out.write_bytes(body)
        fetch.side_effect = [b"store",b"ota",b"store",b"previous",b"store",b"ota",b"old"]
        site.compare_live(self.pages,self.url,deployed=False)
        with self.assertRaisesRegex(ValueError,"ota/manifest"):
            site.compare_live(self.pages,self.url,deployed=False)
        with self.assertRaisesRegex(ValueError,"feedback"):
            site.compare_live(self.pages,self.url,deployed=True)

    @patch.object(site,"github_assets",return_value=[{"name":site.CATALOG}])
    @patch.object(site,"download_verified")
    @patch.object(site,"fetch")
    def test_strips_quarantined_modules_from_old_catalog_and_allows_predeploy_baseline(self, fetch, download, assets):
        bad = dict(id="vib_player", filename="vib_player-1.2.0.canopus", size=3,
                   sha256="b"*64, pages_path="modules/vib_player-1.2.0.canopus",
                   github_url=f"https://github.com/{self.repo}/releases/download/v1.0.0/vib_player-1.2.0.canopus")
        self.manifest["modules"] = [self.mod, bad]
        raw = json.dumps(self.manifest).encode()

        def store(tag, metadata, dest):
            dest.write_bytes(raw if dest.name == site.CATALOG else b"abc")

        download.side_effect = store
        prior = site.restore_catalog("v1.0.1", self.repo, self.root, self.pages)
        self.assertEqual(prior, raw)
        staged = json.loads((self.pages / "manifest.json").read_text())
        self.assertEqual([m["id"] for m in staged["modules"]], ["rec_export"])
        self.assertFalse((self.pages / bad["pages_path"]).exists())
        downloaded = [call.args[2].name for call in download.call_args_list]
        self.assertNotIn(bad["filename"], downloaded)

        (self.pages / "ota").mkdir(exist_ok=True, parents=True)
        (self.pages / "ota/manifest.json").write_bytes(b"ota")
        (self.pages / "feedback").mkdir(exist_ok=True, parents=True)
        (self.pages / "feedback/index.html").write_bytes(b"fb")

        # Pre-deploy accepts either the pre-quarantine GitHub catalog or the sanitized one.
        fetch.side_effect = [raw, b"ota", (self.pages / "manifest.json").read_bytes(), b"ota"]
        site.compare_live(self.pages, self.url, deployed=False, prior_manifest=prior)
        site.compare_live(self.pages, self.url, deployed=False, prior_manifest=prior)

        # Post-deploy strictly requires the sanitized manifest (with vib_player removed).
        fetch.side_effect = [raw, b"ota", b"fb"]
        with self.assertRaisesRegex(ValueError, "manifest.json"):
            site.compare_live(self.pages, self.url, deployed=True, prior_manifest=prior)

    def test_site_only_routes_to_verify(self):
        self.assertEqual(changed_modules(["scripts/stage_store_site.py","scripts/build_docs_site.py",
                                        ".github/workflows/deploy-docs.yml"]),[])
