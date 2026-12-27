#!/usr/bin/env python3
"""Unit tests for rec_export_server/rec_server.py."""

from __future__ import annotations

import http.client
import json
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import quote

sys.path.insert(0, str(Path(__file__).resolve().parent))
import rec_server  # noqa: E402


class _MockUpstreamHandler(BaseHTTPRequestHandler):
    payload = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"

    def log_message(self, fmt: str, *args) -> None:  # pragma: no cover
        return

    def do_HEAD(self) -> None:
        self.send_response(200)
        self.send_header("Content-Type", "video/mp4")
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(len(self.payload)))
        self.end_headers()

    def do_GET(self) -> None:
        rng = self.headers.get("Range")
        if rng:
            parsed = rec_server.parse_byte_range(rng, len(self.payload))
            if parsed is None:
                self.send_response(416)
                self.end_headers()
                return
            start, end = parsed
            chunk = self.payload[start : end + 1]
            self.send_response(206)
            self.send_header("Content-Type", "video/mp4")
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Range", f"bytes {start}-{end}/{len(self.payload)}")
            self.send_header("Content-Length", str(len(chunk)))
            self.end_headers()
            self.wfile.write(chunk)
            return

        self.send_response(200)
        self.send_header("Content-Type", "video/mp4")
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(len(self.payload)))
        self.end_headers()
        self.wfile.write(self.payload)


class RecServerTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)
        self.rec_dir = self.root / "WatchRecordings"
        self.video_dir = self.root / "WatchVideos"
        self.log_dir = self.root / "WatchLogs"
        self.music_dir = self.root / "WatchMusic"
        self.rec_dir.mkdir(parents=True, exist_ok=True)
        self.video_dir.mkdir(parents=True, exist_ok=True)
        self.log_dir.mkdir(parents=True, exist_ok=True)
        self.music_dir.mkdir(parents=True, exist_ok=True)

        self.sample_video = b"FTYPMP4_DEMO_PAYLOAD_0123456789"
        (self.video_dir / "demo.mp4").write_bytes(self.sample_video)

        handler = rec_server.make_handler(
            self.rec_dir,
            video_dir=self.video_dir,
            allow_lan_proxy=False,
            log_dir=self.log_dir,
            music_dir=self.music_dir,
        )
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), handler)
        self.port = self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

        self.upstream = ThreadingHTTPServer(("127.0.0.1", 0), _MockUpstreamHandler)
        self.upstream_port = self.upstream.server_address[1]
        self.upstream_thread = threading.Thread(target=self.upstream.serve_forever, daemon=True)
        self.upstream_thread.start()

    def tearDown(self) -> None:
        self.server.shutdown()
        self.server.server_close()
        self.upstream.shutdown()
        self.upstream.server_close()
        self._tmp.cleanup()

    def _request(
        self,
        method: str,
        path: str,
        body: bytes | None = None,
        headers: dict[str, str] | None = None,
    ) -> tuple[int, dict[str, str], bytes]:
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        try:
            conn.request(method, path, body=body, headers=headers or {})
            resp = conn.getresponse()
            data = resp.read()
            resp_headers = {k.lower(): v for k, v in resp.getheaders()}
            return resp.status, resp_headers, data
        finally:
            conn.close()

    def test_put_upload_without_expect_and_fetch_file(self) -> None:
        payload = b"OggS\x00\x02sample-opus-bytes"
        status, _, body = self._request(
            "PUT",
            "/upload/1734512345",
            body=payload,
            headers={"Content-Length": str(len(payload))},
        )
        self.assertEqual(status, 200)
        self.assertIn(b"OK 1734512345.opus", body)
        saved = self.rec_dir / "1734512345.opus"
        self.assertTrue(saved.is_file())
        self.assertEqual(saved.read_bytes(), payload)

        status, hdrs, fetched = self._request("GET", "/files/1734512345.opus")
        self.assertEqual(status, 200)
        self.assertEqual(hdrs.get("content-type"), "audio/ogg")
        self.assertEqual(fetched, payload)

    def test_video_listing_head_full_and_range_206(self) -> None:
        status, hdrs, raw = self._request("GET", "/videos.json")
        self.assertEqual(status, 200)
        self.assertIn("application/json", hdrs.get("content-type", ""))
        data = json.loads(raw.decode("utf-8"))
        self.assertEqual(len(data["videos"]), 1)
        self.assertEqual(data["videos"][0]["name"], "demo.mp4")
        self.assertEqual(data["videos"][0]["url"], "/videos/demo.mp4")

        status, hdrs, body = self._request("HEAD", "/videos/demo.mp4")
        self.assertEqual(status, 200)
        self.assertEqual(hdrs.get("accept-ranges"), "bytes")
        self.assertEqual(hdrs.get("content-length"), str(len(self.sample_video)))
        self.assertEqual(body, b"")

        status, hdrs, body = self._request("GET", "/videos/demo.mp4")
        self.assertEqual(status, 200)
        self.assertEqual(hdrs.get("accept-ranges"), "bytes")
        self.assertEqual(body, self.sample_video)

        status, hdrs, body = self._request(
            "GET",
            "/videos/demo.mp4",
            headers={"Range": "bytes=4-9"},
        )
        self.assertEqual(status, 206)
        self.assertEqual(
            hdrs.get("content-range"),
            f"bytes 4-9/{len(self.sample_video)}",
        )
        self.assertEqual(body, self.sample_video[4:10])

    def test_proxy_loopback_streaming_range_and_validation(self) -> None:
        upstream_url = f"http://127.0.0.1:{self.upstream_port}/clip.mp4"
        proxy_path = "/proxy?url=" + quote(upstream_url, safe="")

        status, hdrs, body = self._request(
            "GET",
            proxy_path,
            headers={"Range": "bytes=10-15"},
        )
        self.assertEqual(status, 206)
        self.assertEqual(hdrs.get("content-range"), "bytes 10-15/36")
        self.assertEqual(body, b"ABCDEF")

        status, hdrs, body = self._request("HEAD", proxy_path)
        self.assertEqual(status, 200)
        self.assertEqual(hdrs.get("content-length"), "36")
        self.assertEqual(body, b"")

        status, _, body = self._request("GET", "/proxy?url=file:///etc/passwd")
        self.assertEqual(status, 400)
        self.assertIn(b"ERR INVALID_PROXY_URL", body)

        self.assertTrue(rec_server.is_loopback_client("127.0.0.1"))
        self.assertTrue(rec_server.is_loopback_client("::1"))
        self.assertFalse(rec_server.is_loopback_client("192.168.1.5"))


    def test_resumable_upload_status_and_content_range(self) -> None:
        full_payload = b"OggS\x00\x02" + b"A" * 1024 + b"B" * 1024
        total = len(full_payload)
        name = "1734599999"

        status, _, body = self._request("GET", f"/upload_status/{name}?size={total}")
        self.assertEqual(status, 200)
        self.assertEqual(body.decode().strip(), "NONE 0")

        # Simulate interrupted upload by pre-seeding .part with first 1030 bytes
        part_path = self.rec_dir / f".{name}.opus.part"
        part_path.write_bytes(full_payload[:1030])

        status, _, body = self._request("GET", f"/upload_status/{name}?size={total}")
        self.assertEqual(status, 200)
        self.assertEqual(body.decode().strip(), "PARTIAL 1030")

        # Resume remaining bytes with Content-Range (same header sent by curl -C 1030 -T)
        rem = full_payload[1030:]
        status, _, body = self._request(
            "PUT",
            f"/upload/{name}",
            body=rem,
            headers={
                "Content-Range": f"bytes 1030-{total - 1}/{total}",
                "Content-Length": str(len(rem)),
            },
        )
        self.assertEqual(status, 200)
        self.assertIn(f"OK {name}.opus {total}".encode(), body)
        self.assertFalse(part_path.exists())
        self.assertEqual((self.rec_dir / f"{name}.opus").read_bytes(), full_payload)

        # Status now reports DONE so watch skips re-uploading
        status, _, body = self._request("GET", f"/upload_status/{name}?size={total}")
        self.assertEqual(status, 200)
        self.assertEqual(body.decode().strip(), f"DONE {total}")


    def test_system_log_upload_status_fetch_and_security(self) -> None:
        cases = [
            ("log_crash_crash.txt", "crash", "crash.txt", b"PANIC pc=0x60001234\n"),
            ("log_power_tdp0.log", "power", "tdp0.log", b"soc=88% vbat=4120mV\n"),
            ("log_canopus_boot.log", "canopus", "boot.log", b"[canopus] loaded rec_export\n"),
        ]
        for raw_name, category, leaf, payload in cases:
            status, _, body = self._request(
                "GET", f"/upload_status/{raw_name}?size={len(payload)}"
            )
            self.assertEqual(status, 200)
            self.assertEqual(body.decode().strip(), "NONE 0")

            status, _, body = self._request(
                "PUT",
                f"/upload/{raw_name}",
                body=payload,
                headers={"Content-Length": str(len(payload))},
            )
            self.assertEqual(status, 200)
            self.assertIn(f"OK {category}/{leaf} {len(payload)}".encode(), body)
            saved = self.log_dir / category / leaf
            self.assertTrue(saved.is_file())
            self.assertEqual(saved.read_bytes(), payload)

            status, _, body = self._request(
                "GET", f"/upload_status/{raw_name}?size={len(payload)}"
            )
            self.assertEqual(status, 200)
            self.assertEqual(body.decode().strip(), f"DONE {len(payload)}")

            status, hdrs, fetched = self._request("GET", f"/logs/{category}/{leaf}")
            self.assertEqual(status, 200)
            self.assertIn("text/plain", hdrs.get("content-type", ""))
            self.assertEqual(fetched, payload)

        # Reject traversal / invalid log filenames
        for bad in ("log_crash_..etc", "log_crash_", "log_unknown_a.log"):
            status, _, _ = self._request("PUT", f"/upload/{bad}", body=b"x", headers={"Content-Length": "1"})
            self.assertEqual(status, 400)

    def test_music_manifest_and_download(self) -> None:
        mp3_data = b"ID3_DEMO_AUDIO_PAYLOAD_0123456789"
        lrc_data = "[00:01.00]你好世界\n".encode("utf-8")
        (self.music_dir / "夜曲.mp3").write_bytes(mp3_data)
        (self.music_dir / "夜曲.lrc").write_bytes(lrc_data)

        status, _, body = self._request("GET", "/music.json")
        self.assertEqual(status, 200)
        info = json.loads(body.decode("utf-8"))
        names = [f["name"] for f in info["files"]]
        self.assertEqual(names, ["夜曲.lrc", "夜曲.mp3"])

        status, _, body = self._request("GET", "/music_manifest.txt")
        self.assertEqual(status, 200)
        lines = body.decode("utf-8").strip().splitlines()
        self.assertEqual(lines, [f"{len(lrc_data)}\t夜曲.lrc", f"{len(mp3_data)}\t夜曲.mp3"])

        status, hdrs, body = self._request("GET", f"/music/{quote('夜曲.mp3')}")
        self.assertEqual(status, 200)
        self.assertEqual(body, mp3_data)
        self.assertEqual(hdrs.get("accept-ranges"), "bytes")

        status, _, body = self._request(
            "GET", f"/music/{quote('夜曲.mp3')}", headers={"Range": "bytes=4-9"}
        )
        self.assertEqual(status, 206)
        self.assertEqual(body, mp3_data[4:10])

    def test_music_upload_and_delete(self) -> None:
        mp3 = b"FAKE_MP3_BYTES_1234"
        lrc = "[00:02.00]测试歌词\n".encode("utf-8")

        # Raw upload (.mp3)
        status, _, body = self._request(
            "POST",
            f"/music/upload?name={quote('测试歌.mp3')}",
            body=mp3,
            headers={"Content-Length": str(len(mp3))},
        )
        self.assertEqual(status, 200)
        res = json.loads(body.decode("utf-8"))
        self.assertTrue(res["ok"])
        self.assertEqual((self.music_dir / "测试歌.mp3").read_bytes(), mp3)

        # Multipart upload (.lrc)
        boundary = "----WatchMusicTestBoundary"
        mp_body = (
            f"--{boundary}\r\n"
            f'Content-Disposition: form-data; name="file"; filename="测试歌.lrc"\r\n'
            f"Content-Type: text/plain\r\n\r\n"
        ).encode("utf-8") + lrc + f"\r\n--{boundary}--\r\n".encode("utf-8")
        status, _, body = self._request(
            "POST",
            "/music/upload",
            body=mp_body,
            headers={
                "Content-Type": f"multipart/form-data; boundary={boundary}",
                "Content-Length": str(len(mp_body)),
            },
        )
        self.assertEqual(status, 200)
        self.assertEqual((self.music_dir / "测试歌.lrc").read_bytes(), lrc)

        # Reject path traversal / disallowed extensions
        for bad in ("../evil.mp3", "bad.sh", ".hidden.mp3"):
            status, _, _ = self._request(
                "POST",
                f"/music/upload?name={quote(bad)}",
                body=b"x",
                headers={"Content-Length": "1"},
            )
            self.assertEqual(status, 400)

        # Delete
        status, _, _ = self._request("POST", f"/music/delete?name={quote('测试歌.mp3')}")
        self.assertEqual(status, 200)
        self.assertFalse((self.music_dir / "测试歌.mp3").exists())


if __name__ == "__main__":
    unittest.main()
