"""Warm both public watch routes and verify the uploaded batch without credentials."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import sys
import time
from urllib.request import Request, urlopen

ORIGINS = ("https://canopus-store-o65m.pages.dev", "https://store-cf.luomu-theend.xyz")


def verify_one(url, hour, size, digest):
    request = Request(url, headers={"User-Agent": "o65m-elpo-distribution-check/1.0"})
    for attempt in range(3):
        try:
            with urlopen(request, timeout=12) as response:
                actual_hour = response.headers.get("X-ELPO-First-Hour")
                data = response.read(size + 1)
                if response.status != 200 or actual_hour != str(hour):
                    raise ValueError(f"HTTP {response.status}, GPS hour {actual_hour}, expected {hour}")
                if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
                    raise ValueError(f"ELPO size or SHA-256 mismatch at hour {hour}")
                print(f"Verified {url} hour={hour} bytes={size} sha256={digest}", flush=True)
                return
        except (OSError, ValueError) as exc:
            if attempt == 2:
                raise RuntimeError(f"{url}: {exc}") from exc
            time.sleep(2 ** attempt)


def verify_batch(manifest):
    files = manifest["files"]
    if not {"gps", "gal"} <= files.keys() <= {"gps", "gal", "bds"}:
        raise ValueError("Expected GPS and Galileo, optionally BeiDou")
    checks = []
    for kind, meta in files.items():
        if meta["first_hour"] != manifest["first_hour"] or not 0 < meta["size"] <= 131072:
            raise ValueError(f"Unexpected ELPO metadata for {kind}")
        for origin in ORIGINS:
            checks.append((f"{origin}/api/ephemeris/{kind}", manifest["first_hour"],
                           meta["size"], meta["sha256"]))
    with ThreadPoolExecutor(max_workers=6) as pool:
        futures = [pool.submit(verify_one, *args) for args in checks]
        for future in futures:
            future.result()


if __name__ == "__main__":
    verify_batch(json.loads(Path(sys.argv[1]).read_bytes()))
