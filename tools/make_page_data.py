"""Writes server/static/report.json, the report's results shown on the dashboard, from data/results.

With --check, writes nothing and fails if the committed file is not what the results give.
"""

import csv
import json
import math
import sys
from itertools import groupby
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RESULTS = ROOT / "data" / "results"
OUT = ROOT / "server" / "static" / "report.json"
CRASHES = ("black_monday_1987", "october_2008_week", "covid_2020_week")


def rows(name):
    with open(RESULTS / f"{name}.csv", newline="") as f:
        return list(csv.DictReader(f))


def rms(values):
    return math.sqrt(sum(v * v for v in values) / len(values))


def expiry(days, quotes):
    points = [[float(q["strike"]), 100 * float(q["market_vol"]), 100 * float(q["model_vol"])] for q in quotes]
    return {"days": int(days), "gap": round(rms([m - k for _, k, m in points]), 2),
            "quotes": [[strike, round(market, 2), round(model, 2)] for strike, market, model in points]}


def crash(row):
    return {"id": row["scenario"], "price": round(100 * math.expm1(float(row["spot_return"])), 1),
            "vol": round(100 * float(row["vol_change"])), "loss": round(float(row["loss"]), 1),
            "priceOnly": round(float(row["loss_spot_only"]), 1), "volOnly": round(float(row["loss_vol_only"]), 1)}


def page_data():
    by_name = {r["scenario"]: r for r in rows("stress_scenarios")}
    quotes = groupby(rows("heston_calibration"), key=lambda r: r["days"])
    return {"expiries": [expiry(days, list(q)) for days, q in quotes], "crashes": [crash(by_name[c]) for c in CRASHES]}


def main():
    text = json.dumps(page_data(), separators=(",", ":")) + "\n"
    if "--check" not in sys.argv[1:]:
        OUT.write_text(text, newline="\n")
    elif not OUT.exists() or OUT.read_text() != text:
        sys.exit("server/static/report.json is out of date: run python tools/make_page_data.py")


if __name__ == "__main__":
    main()
