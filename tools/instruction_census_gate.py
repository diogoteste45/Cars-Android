#!/usr/bin/env python3
"""Compare exact unsupported form IDs. Use only local game census or synthetic CI."""
import argparse
import csv
import json
from pathlib import Path

def check(census, allow):
    rows=list(csv.DictReader(census.open(encoding="utf-8"),delimiter="\t"))
    if not rows or not any(r["section"]==".text" for r in rows):
        raise ValueError("Missing .text census")
    ids=set()
    for r in rows:
        n, a, b, both=(int(r[k]) for k in ("total","aot_unproven","interpreter_unsupported","both_unproven"))
        if not (0<=both<=min(a,b)<=max(a,b)<=n and both>=a+b-n):
            raise ValueError("Invalid counts: "+repr(r))
        if r["section"]==".text" and both:
            ids.add(r["section"]+"|"+r["form"])
    policy=json.loads(allow.read_text(encoding="utf-8"))
    expected={x["id"] for x in policy["cases"]}
    if len(expected)!=len(policy["cases"]) or any(not x["plan"].strip() for x in policy["cases"]):
        raise ValueError("Duplicate ID or missing closure plan")
    print("Known:",sorted(ids&expected),"New:",sorted(ids-expected),"Missing:",sorted(expected-ids))
    return ids!=expected

if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("census",type=Path);p.add_argument("allow",type=Path)
    a=p.parse_args()
    raise SystemExit(check(a.census,a.allow))
