import hashlib
import io
import unittest
from unittest.mock import patch

from . import verify_distribution as dist


class DistributionTest(unittest.TestCase):
    data = b"elpo"
    digest = hashlib.sha256(data).hexdigest()

    def response(self, body=data, hour="411852"):
        res = io.BytesIO(body)
        res.status = 200
        res.headers = {"X-ELPO-First-Hour": hour}
        return res

    def test_both_routes_for_only_generated_constellations(self):
        for kinds in (["gps", "gal"], ["gps", "gal", "bds"]):
            meta = {"first_hour": 411852, "size": 4, "sha256": self.digest}
            with patch.object(dist, "verify_one") as check:
                dist.verify_batch({"first_hour": 411852, "files": dict.fromkeys(kinds, meta)})
                self.assertEqual(check.call_count, len(kinds) * 2)
                self.assertEqual({call.args for call in check.call_args_list}, {
                    (origin + "/api/ephemeris/" + kind, 411852, 4, self.digest)
                    for origin in dist.ORIGINS for kind in kinds
                })
        with self.assertRaises(ValueError):
            dist.verify_batch({"files": {"bds": meta}})

    def test_retry_stale_then_reject_persistent_mismatch(self):
        url = dist.ORIGINS[0] + "/api/ephemeris/gps"
        with patch.object(dist.time, "sleep"), patch.object(dist, "urlopen") as get:
            get.side_effect = [self.response(hour="411846"), self.response()]
            with patch("builtins.print"):
                dist.verify_one(url, 411852, len(self.data), self.digest)
            self.assertEqual(get.call_count, 2)
            self.assertFalse(get.call_args.args[0].has_header("Authorization"))
            for bad in [b"fake", b"elpo!", b"elp"]:
                get.side_effect = [self.response(bad) for _ in range(3)]
                with self.assertRaisesRegex(RuntimeError, "SHA-256 mismatch"):
                    dist.verify_one(url, 411852, len(self.data), self.digest)
