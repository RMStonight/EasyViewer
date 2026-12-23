#!/usr/bin/env python3
"""Validate handoff inputs, then optionally compare a local app's measured metrics."""
import argparse
import csv
import hashlib
import json
import math
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STAGES = ["M" + str(i) for i in range(8)]

def require(test, message):
    if not test:
        raise ValueError(message)

def unique(pairs):
    obj = {}
    for key, value in pairs:
        require(key not in obj, "duplicate JSON key: " + key)
        obj[key] = value
    return obj

def read(path):
    obj = json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique)
    require(isinstance(obj, dict), "top-level object required")
    return obj

def finite(num):
    return type(num) in (int, float) and math.isfinite(num)

def baseline():
    data = read(ROOT / "qa/expected.json")
    require(data.get("schema") == 1, "wrong baseline schema")
    fixtures = data["fixtures"]
    require(set(fixtures) == {"F%02d" % i for i in range(1,10)}, "fixture list mismatch")
    for key, f in fixtures.items():
        path = ROOT / "fixtures" / f["file"]
        require(path.name == f["file"] and path.name.startswith(key + "_"), key + " filename")
        sig = hashlib.sha256(path.read_bytes()).hexdigest()
        require(sig == f["sha256"], "fixture hash mismatch: " + key)
    items = data["metrics"]
    require(isinstance(items,dict) and items, "metrics missing")
    for key, entry in items.items():
        require(key.split(".")[0] in fixtures, "unknown fixture " + key)
        require(entry["since"] in STAGES[2:], "bad stage " + key)
        require(finite(entry["value"]) and finite(entry["abs_tol"]) and entry["abs_tol"] >= 0, "bad metric " + key)
        require(entry["unit"] in ("mm","deg","count") and entry["selection"], "bad unit or selection " + key)
    with (ROOT / "qa/acceptance.csv").open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.DictReader(stream))
    require([r["ID"] for r in rows] == ["QA%02d" % i for i in range(1,45)], "case list mismatch")
    for r in rows:
        require(r["阶段"] in STAGES and r["操作"] and r["合格条件"], "bad row " + r["ID"])
        for f in re.findall(r"F\d\d",r["输入"]):
            require(f in fixtures, "bad case fixture " + f)
    print("INPUTS OK: %d fixture hashes, %d cases, %d metric definitions. This does not test the app." % (len(fixtures),len(rows),len(items)))
    return items

def compare(items, path, stage):
    doc = read(path)
    require(type(doc.get("schema")) is int and doc["schema"] == 1, "report schema must be 1")
    require(isinstance(doc.get("build"),str) and doc["build"].strip(), "missing build ID")
    require(isinstance(doc.get("metrics"),dict), "metrics object required")
    actual = doc["metrics"]
    selected = {k:v for k,v in items.items() if v["since"] <= stage}
    require(selected, "no applicable metrics")
    problems = []
    for k,entry in selected.items():
        n = actual.get(k)
        if not finite(n):
            problems.append(k + " missing or not a finite number")
        elif abs(n-entry["value"]) > entry["abs_tol"]:
            problems.append("%s: got %r, expected %r +/- %r %s" % (k,n,entry["value"],entry["abs_tol"],entry["unit"]))
    extras = sorted(set(actual)-set(items))
    if extras:
        print("Unscored extra keys: " + ", ".join(extras))
    for problem in problems:
        print("FAIL " + problem, file=sys.stderr)
    print("%s numeric checks: %d/%d passed. UI and manual cases are separate." % (stage,len(selected)-len(problems),len(selected)))
    return 1 if problems else 0

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--report",type=Path)
    p.add_argument("--through",choices=STAGES[2:])
    args=p.parse_args()
    if bool(args.report) != bool(args.through):
        p.error("--report and --through must be supplied together")
    try:
        items=baseline()
        if args.report:
            return compare(items,args.report,args.through)
        return 0
    except (OSError,ValueError,KeyError,TypeError,OverflowError,csv.Error,AttributeError) as exc:
        print("Input error: " + str(exc),file=sys.stderr)
        return 2

if __name__=="__main__":
    sys.exit(main())
