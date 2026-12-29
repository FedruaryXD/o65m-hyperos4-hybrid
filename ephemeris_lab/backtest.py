"""Independent WHU forecast vs GFZ GBM historical check. Offline cache optional."""
import argparse
from datetime import datetime
import hashlib
import json
import math
from pathlib import Path

from . import beidou as b
from . import compute as c


def compare_day(day, whu=b.fetch_whu, gbm=b.fetch_gbm):
    if day != datetime(day.year, day.month, day.day):
        raise ValueError("expected GPS midnight")
    forecast, reference = whu(day-c.DAY), gbm(day)
    predicted = b.bds_grid(forecast, day-c.DAY)[288:]
    truth = b.bds_grid(reference, day, "gbm")
    blocks = []
    for start in range(0,288,72):
        old, new = predicted[start:start+72], truth[start:start+72]
        metrics = c.residuals(old, new, "C")
        common = set.intersection(*(set(row) for row in old+new))
        if not common or not metrics["position_m"]["n"]:
            raise ValueError("no comparable BeiDou data")
        worst, svid, epoch = max((math.dist(a[sv][:3], b_[sv][:3]), sv, start+i)
                                 for i,(a,b_) in enumerate(zip(old,new))
                                 for sv in sorted(common) if a[sv] and b_[sv])
        blocks.append(dict(metrics, start_hour=start//12, satellites=len(common),
                           worst=dict(m=round(worst,4), sv=svid, minute_of_day=epoch*5)))
    return {"day_gps":day.date().isoformat(), "predicted":b.whu_url(day-c.DAY),
            "reference":b.gbm_url(day),
            "sha256":[hashlib.sha256(data).hexdigest() for data in (forecast,reference)],
            "segments":blocks}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("day",type=datetime.fromisoformat)
    parser.add_argument("--pair",nargs=2,type=Path,metavar=("WUM_SP3_GZ","GBM_SP3_GZ"))
    args = parser.parse_args()
    if args.pair:
        report = compare_day(args.day,lambda _: args.pair[0].read_bytes(),lambda _: args.pair[1].read_bytes())
    else:
        report = compare_day(args.day)
    print(json.dumps(report,indent=2))
