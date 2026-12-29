"""Private v2: exact-epoch WHU BeiDou predictions alongside unmodified GFZ data."""
import argparse
from datetime import timedelta
import ftplib
import hashlib
import json
from pathlib import Path
import time
import urllib.request

from . import compute as c

HOST = "igs.gnsswhu.cn"
BKG = "https://igs.bkg.bund.de/root_ftp/IGSac/products"


def whu_url(start):
    week = (start-c.EPOCH).days // 7
    return f"ftp://{HOST}/pub/gnss/products/mgex/{week}/WUM0MGXNRT_{start:%Y%j%H}00_02D_05M_ORB.SP3.gz"


def gbm_url(start):
    week = (start-c.EPOCH).days // 7
    return f"{BKG}/{week}/GBM0MGXRAP_{start:%Y%j}0000_01D_05M_ORB.SP3.gz"


class SourceUnavailable(Exception):
    """WHU transport outage or a product not yet published."""


def fetch_whu(start):
    # Public anonymous FTP, not an authenticated source. No redirects or
    # server-specified passive host. Never pass lab credentials to this client.
    for attempt in range(3):
        buf = bytearray()
        def consume(chunk):
            if len(buf) + len(chunk) > c.LIMIT:
                raise ValueError("archive too large")
            buf.extend(chunk)
        try:
            with ftplib.FTP(HOST, timeout=35) as ftp:
                ftp.login()
                ftp.retrbinary("RETR " + whu_url(start).split(HOST, 1)[1], consume)
            return bytes(buf)
        except ftplib.error_perm as exc:
            if not str(exc).startswith("550"):
                raise
            raise SourceUnavailable("WHU product unavailable") from exc
        except (OSError, EOFError, ftplib.error_temp) as exc:
            if attempt == 2:
                raise SourceUnavailable("WHU transport unavailable") from exc
            time.sleep(2**attempt)


def fetch_gbm(start):
    with urllib.request.urlopen(gbm_url(start), timeout=35) as response:
        data = response.read(c.LIMIT + 1)
    if len(data) > c.LIMIT:
        raise ValueError("GBM archive too large")
    return data


def bds_grid(data, start, product="whu"):
    rows = c.parse(data, start, product=product)
    return [{s: v for s, v in row.items() if s.startswith("C")} for row in rows]


def extend(v1, fetch=fetch_whu):
    if (v1.get("schema") != "o65m.orbits.lab.v1" or v1.get("watch_compatible") is not False
            or v1.get("experimental") is not True or v1["start_gps_s"] % 21600
            or any(s.startswith("C") for s in v1["states"])):
        raise ValueError("expected experimental GFZ-only input")
    start = c.EPOCH + timedelta(seconds=v1["start_gps_s"]) - c.DAY
    sources = list(v1["sources"])
    grids = []
    for epoch in (start, start - c.SLOT):
        data = fetch(epoch)
        grids.append(bds_grid(data, epoch))
        sources.append(dict(url=whu_url(epoch), sha256=hashlib.sha256(data).hexdigest()))
    current, prior = grids
    series = c.states(current, "C")
    error = c.compare(prior, current, "C")
    return {**v1, "schema": "o65m.orbits.lab.v2", "sources": sources,
            "bds_source": "WUM0MGXNRT", "bds_transport": "anonymous-ftp",
            "coverage": {**v1["coverage"], "C": len(series)},
            "previous_6h": {**v1["previous_6h"], **error},
            "states": {**v1["states"], **series}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    result = extend(json.loads(args.input.read_bytes()))
    print(result["coverage"], result["previous_6h"]["C"])
    args.output.write_text(json.dumps(result, separators=(",", ":"), allow_nan=False))
