import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from scripts.build_docs_site import build_site, render_releases_page


class TestBuildDocsSite(unittest.TestCase):
    def test_only_link_existing_tagged_downloads(self):
        prefix = "https://github.com/owner/project/releases/download/v2.8.0/"
        plain = "3.110.078_o65m_os4.zip"
        private = "3.110.078_o65m_os4_private.zip"
        tagged = plain[:-4] + "_v2.8.0.zip"
        old = render_releases_page("owner/project", "v2.8.0", {plain,private})
        self.assertIn(prefix + plain, old)
        self.assertNotIn(prefix + tagged, old)
        mixed = render_releases_page("owner/project", "v2.8.0", {plain,private,tagged})
        self.assertIn(prefix + tagged, mixed)
        self.assertIn(prefix + private, mixed)

    def test_feedback_watch_groups(self) -> None:
        repo_root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as td:
            out = Path(td)
            build_site(repo_root, out, "owner/project", "v1.2.13")
            page = (out / "feedback/index.html").read_text(encoding="utf-8")
            css = (out / "assets/site.css").read_text(encoding="utf-8")
            worker = (out / "_worker.js").read_text(encoding="utf-8")

        self.assertIn('<details class="fb-group"><summary>', page)
        self.assertIn("批重复日志", page)
        self.assertIn("个附件", page)
        self.assertIn(".fb-group[open] .fb-collapsed", css)
        self.assertIn("15 分钟", page)
        for script in (worker, page):
            self.assertIn("15 * 60 * 1000", script)
            self.assertIn("same_watch_client", script)
        self.assertNotIn("client_hash", page)
        self.assertNotRegex(worker, r"(?i)\b(?:ALTER|DROP) TABLE\b")

    @unittest.skipUnless(shutil.which("node"), "Node is required to execute the generated Worker")
    def test_feedback_worker(self) -> None:
        version = subprocess.check_output(["node", "-p", "process.versions.node"], text=True)
        if tuple(map(int, version.strip().split(".")[:2])) < (22, 13):
            self.skipTest("node:sqlite requires Node 22.13+ without flags")
        result = subprocess.run(
            ["node", "--test", "scripts/test_feedback_worker.mjs"],
            cwd=Path(__file__).resolve().parents[1],
            text=True, capture_output=True,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_build_site_preserves_store_files_and_renders_all_pages(self) -> None:
        repo_root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as td:
            out = Path(td)
            (out / "manifest.json").write_text('{"ok": true}\n', encoding="utf-8")

            build_site(repo_root, out, "xxvinciaxx/RedmiWatch5-ReserchNote", "v1.2.13")

            for rel in (
                "index.html",
                "user/index.html",
                "dev/index.html",
                "agent/index.html",
                "roadmap/index.html",
                "releases/index.html",
                "feedback/index.html",
                "_worker.js",
                "assets/site.css",
                "assets/site.js",
            ):
                self.assertTrue((out / rel).is_file(), f"missing {rel}")

            self.assertEqual((out / "manifest.json").read_text(encoding="utf-8"), '{"ok": true}\n')

            landing = (out / "index.html").read_text(encoding="utf-8")
            user_html = (out / "user/index.html").read_text(encoding="utf-8")
            dev_html = (out / "dev/index.html").read_text(encoding="utf-8")
            agent_html = (out / "agent/index.html").read_text(encoding="utf-8")
            road_html = (out / "roadmap/index.html").read_text(encoding="utf-8")
            rel_html = (out / "releases/index.html").read_text(encoding="utf-8")
            fb_html = (out / "feedback/index.html").read_text(encoding="utf-8")
            worker_js = (out / "_worker.js").read_text(encoding="utf-8")

            for path in ("/user/", "/dev/", "/agent/", "/roadmap/", "/releases/", "/feedback/"):
                self.assertIn(path, landing)
            self.assertIn("sleep_h4", user_html)
            self.assertIn("0x60D699A0", dev_html)
            self.assertIn("Coding Agent", agent_html)
            self.assertIn("开发计划与进度", road_html)
            self.assertIn("/releases/tag/v1.2.13", rel_html)
            self.assertIn("/releases/download/v1.2.13/3.110.078_o65m_os4.zip", rel_html)
            self.assertIn("全量固件包", rel_html)
            self.assertIn("3.110.078_o65m_os4.zip", rel_html)
            self.assertIn("3.110.078_o65m_os4_private.zip", rel_html)
            self.assertNotIn("3.110.078_o65m_os4_lab.zip", rel_html)
            self.assertIn("/ota/manifest.json", rel_html)
            self.assertIn("代码和资源的共同适用版本", rel_html)
            self.assertIn("p.code_compatible_from_tags", rel_html)
            self.assertIn("p.resource_compatible_from_tags", rel_html)
            self.assertNotIn("三档均内置", rel_html)
            self.assertIn("/api/feedback", fb_html)
            self.assertIn("FEEDBACK_DB", worker_js)
            self.assertIn("env.ASSETS.fetch", worker_js)
            self.assertNotIn("db.exec(", worker_js)
            self.assertIn("db.prepare(SCHEMA_SQL).run()", worker_js)
            self.assertIn("db.prepare(ATTACHMENTS_SCHEMA_SQL).run()", worker_js)
            self.assertIn("FEEDBACK_BUCKET", worker_js)
            self.assertIn("MAX_UPLOAD_BYTES = 25 * 1024 * 1024", worker_js)
            self.assertIn("/api/feedback/upload", fb_html)
            self.assertIn("单文件 ≤ 25 MB", fb_html)
            self.assertIn("/api/feedback/files/", worker_js)
            self.assertRegex(fb_html, r'accept="[^"]*\.arh(?:,|")')
            self.assertIn('ephemeris: "星历"', fb_html)
            self.assertIn('".arh"', worker_js)
            self.assertIn('[星历样本]', worker_js)
            self.assertNotIn('[原厂星历]', worker_js)
            self.assertIn("/api/ephemeris", worker_js)
            self.assertIn("https://o65m-elpo-lab.kanevincia.workers.dev/v2/elpo/", worker_js)
            self.assertNotIn("sxsznb.cn", worker_js)


if __name__ == "__main__":
    unittest.main()
