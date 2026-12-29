"""Exercise the real HTTP parser and handlers without listening on a socket."""

import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import MagicMock, patch
from urllib.error import HTTPError

from rec_export_server import rec_server


class RecHandlerTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.handler = rec_server.make_handler(self.root, video_dir=self.root)

    def request(self, line, headers="", data=b""):
        handler = self.handler.__new__(self.handler)
        handler.client_address = ("127.0.0.1", 12345)
        handler.log_message = lambda *args: None
        handler.rfile = io.BytesIO(f"{line} HTTP/1.1\r\nHost: localhost\r\n{headers}\r\n".encode() + data)
        handler.wfile = io.BytesIO()
        handler.handle_one_request()
        return handler.wfile.getvalue()

    def test_range_unit_case_and_invalid_numbers(self):
        (self.root / "demo.mp4").write_bytes(b"abcdef")
        response = self.request("GET /videos/demo.mp4", "Range: Bytes=-2\r\n")
        self.assertIn(b"206 Partial Content", response)
        self.assertTrue(response.endswith(b"\r\n\r\nef"))
        for value in ["bytes=-0", "bytes=6-", "bytes=3-2", "bytes=" + "9" * 5000 + "-"]:
            with self.subTest(value=value[:14]):
                response = self.request("GET /videos/demo.mp4", f"Range: {value}\r\n")
                self.assertIn(b"416 ", response)
                self.assertIn(b"Content-Range: bytes */6", response)

    def test_resuming_shorter_recording_truncates_old_tail_and_sends_one_continue(self):
        (self.root / ".123.opus.part").write_bytes(b"abcdef")
        response = self.request("PUT /upload/123", "Content-Length: 2\r\nContent-Range: bytes 2-3/4\r\n"
                                "Expect: 100-continue\r\n", b"xy")
        self.assertEqual((self.root / "123.opus").read_bytes(), b"abxy")
        self.assertEqual(response.count(b"100 Continue"), 1)

    def test_inconsistent_lengths_leave_partial_upload_intact(self):
        part = self.root / ".123.opus.part"
        part.write_bytes(b"abc")
        for length in ["2", "-1", "oops"]:
            response = self.request("PUT /upload/123", f"Content-Length: {length}\r\n"
                                    "Content-Range: bytes 0-2/6\r\n", b"xy")
            self.assertIn(b"400 ", response)
            self.assertEqual(part.read_bytes(), b"abc")

    def test_proxy_bad_url(self):
        for url in ("http://[", "http://example.org:bad/"):
            self.assertIn(b"400 ", self.request("GET /proxy?url=" + url))

    def test_upstream_http_error_closed_and_head_has_no_body(self):
        body = io.BytesIO(b"missing")
        error = HTTPError("https://example.org", 404, "missing", {}, body)
        with patch.object(rec_server.urllib.request, "urlopen", side_effect=error):
            response = self.request("HEAD /proxy?url=https://example.org")
        self.assertTrue(body.closed)
        self.assertIn(b"404 ", response)
        self.assertTrue(response.endswith(b"\r\n\r\n"))

    def test_upstream_timeout_after_headers_does_not_append_a_second_response(self):
        upstream = MagicMock(status=200, headers={})
        upstream.__enter__.return_value = upstream
        upstream.read.side_effect = [b"video", TimeoutError()]
        with patch.object(rec_server.urllib.request, "urlopen", return_value=upstream):
            response = self.request("GET /proxy?url=https://example.org")
        self.assertEqual(response.count(b"HTTP/1.1 "), 1)
        self.assertTrue(response.endswith(b"\r\n\r\nvideo"))
        upstream.__exit__.assert_called_once()
