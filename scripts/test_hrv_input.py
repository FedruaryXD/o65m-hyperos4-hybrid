"""Regression coverage for partial HRV exports and malformed watch records."""

import io
import json
from pathlib import Path
import tempfile
import unittest

from scripts import hrv_dashboard, hrv_export_server, hrv_open_export


class HrvInputTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def test_jsonl_readers_isolate_bad_utf8_and_keep_later_nights(self):
        path = self.root / "sleep.jsonl"
        path.write_bytes(b'\xef\xbb\xbf{"v":6,"date":20260417}\n{"ts":1,"label":"\xff"}\n'
                         b'{"v":6,"date":20260418}\n')
        for parse in [hrv_open_export.parse_hrv_jsonl, hrv_open_export.parse_sleep_v6_jsonl]:
            with self.subTest(parser=parse.__name__):
                self.assertEqual([r["date"] for r in parse(str(path))], ["2026-04-17", "2026-04-18"])

    def test_unrepresentable_time_skipped_or_falls_back_to_valid_sleep_start(self):
        path = self.root / "history.jsonl"
        path.write_text('{"ts":1e30}\n{"ts":true}\n{"v":6,"start":1700000000,"end":1e30}\n'
                        '{"ts":1700000001,"rmssd":' + '9' * 400 + '}\n', encoding="utf-8")
        records = hrv_open_export.parse_hrv_jsonl(str(path))
        self.assertEqual([r["ts"] for r in records], [1700000000000, 1700000001000])
        self.assertIsNone(records[0]["sleepSummary"]["endTs"])
        self.assertIsNone(records[1]["rmssd"])

    def test_bad_rows_do_not_discard_sibling_sessions_or_break_dashboard(self):
        (self.root / "hrv_summary_test.csv").write_text(
            "timestamp_ms,datetime_local\n1e30,bad\n1700000000000,\n", encoding="utf-8")
        payload = {"sessions": [None, {"ts": 1e30}, {"ts": 1700000001000, "metrics": [1], "mode": 1, "rrMs": 4, "ppg": 5},
                                {"ts": 1700000002000, "hasRaw": True, "rrMs": [810, 820]}]}
        (self.root / "hrv_raw_test.json").write_text(json.dumps(payload), encoding="utf-8-sig")
        store = hrv_dashboard.ExportsStore(str(self.root))
        rows, _ = store.get_records()
        self.assertEqual([r["ts"] for r in rows], [1700000000000, 1700000001000, 1700000002000])
        self.assertEqual(store.get_session_detail(1700000002000)["rrMs"], [810, 820])

    def test_invalid_batch_returns_client_error_before_any_rows_are_saved(self):
        handler_cls = hrv_export_server.make_handler(str(self.root))
        for route, key in [("daemon-sync", "records"), ("start", "history")]:
            for bad in [None, {"ts": "broken"}, {"ts": 1e30}]:
                with self.subTest(route=route, bad=bad):
                    body = json.dumps({key: [{"ts": 1700000000000}, bad]}).encode()
                    handler = handler_cls.__new__(handler_cls)
                    handler.rfile = io.BytesIO(
                        f"POST /hrv-export/{route} HTTP/1.1\r\nHost: localhost\r\n"
                        f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
                    handler.wfile = io.BytesIO()
                    handler.handle_one_request()
                    self.assertIn(b"HTTP/1.1 400 ", handler.wfile.getvalue())
                    self.assertEqual(list(self.root.iterdir()), [])
