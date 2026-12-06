#!/usr/bin/env python3
"""Validate the address-free aggregate manifest and exact set of outstanding IDs.
The game-specific coarse census is not in public Git. This is a manifest gate,
not proof that every instruction executes. The independent detailed PE census
gate and native differential tests remain separate blocking checks.
"""
import csv
import json
from pathlib import Path

root = Path(__file__).resolve().parents[1]
manifest = json.loads((root/"docs/cars-census-gap-summary.json").read_text())
with (root/"docs/cars-census-gaps.tsv").open(encoding="utf-8",newline="") as f:
    rows = list(csv.DictReader(f,delimiter="\t"))
ids = [r["id"] for r in rows]
expected = manifest["known_gap_ids"]
if len(ids) != len(set(ids)) or sorted(ids) != expected:
    raise SystemExit("Known gap IDs changed: new="+repr(sorted(set(ids)-set(expected)))+" missing="+repr(sorted(set(expected)-set(ids))))
for row in rows:
    if row["id"] != row["mnemonic"]+"|"+row["operand_form"] or not row["closure_plan"].strip() or int(row["count"])<=0:
        raise SystemExit("Malformed gap record")
    if row["classification"] not in {"missing_mnemonic","missing_mmx_form","operand_unproven","prefix_unresolved","unclassified"}:
        raise SystemExit("Invalid classification")
for k,v in manifest["classification"].items():
    if k=="covered_candidate":
        continue
    matching=[r for r in rows if r["classification"]==k]
    if len(matching)!=v["forms"] or sum(int(r["count"]) for r in matching)!=v["occurrences"]:
        raise SystemExit("Aggregate totals mismatch: "+k)
print("Exact enumerated gap manifest:",len(ids),"IDs; coverage not yet certified")
