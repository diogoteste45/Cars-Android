#!/usr/bin/env python3
"""Strict synthetic x87 audit. Never replaces committed goldens or masks a bit."""
import argparse
import collections
import gzip
import json
import platform
import subprocess
import tempfile
from pathlib import Path
from native_vectors import ROOT, FAMILIES, forms, invoke

def read(path):
    with gzip.open(path, "rt") as f:
        return [json.loads(line) for line in f]

def cpu():
    p = Path("/proc/cpuinfo")
    details = {}
    if p.exists():
        for line in p.read_text().splitlines():
            key, sep, value = line.partition(":")
            key = key.strip()
            if sep and key in {"vendor_id", "model name", "cpu family", "model", "stepping", "microcode"}:
                details.setdefault(key, value.strip())
    return {"machine": platform.machine(), **details}

def capture(golden, dest):
    if platform.machine() != "x86_64":
        raise SystemExit("Native x87 reference must run on x86-64")
    vectors = read(golden)
    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory)
        exe = tmp / "oracle"
        with (tmp / "native_cases_generated.inc").open("w") as f:
            for offset, family in enumerate(FAMILIES):
                for i, (_, code, _) in enumerate(forms(family)):
                    f.write(f'NATIVE({offset*1000+i}, ".byte '+",".join(f"0x{x:02x}" for x in code)+'")\n')
        subprocess.run(["g++", "-std=c++20", "-O2", "-fno-omit-frame-pointer",
                        "-mno-red-zone", "-I", str(tmp), str(ROOT/"native_oracle.cpp"),
                        "-o", str(exe)], check=True)
        rows = invoke(exe, "x87", vectors)
    dest.parent.mkdir(parents=True, exist_ok=True)
    with gzip.open(dest, "wt") as f:
        for v, row in zip(vectors, rows):
            f.write(json.dumps({"i": v["i"], "name": v["name"], "o": row, "cpu": cpu_info})+"\n")
    print("Captured", len(rows), "exact inputs on", cpu_info)

def compare(golden, live, runner, report):
    vectors, reference = read(golden), read(live)
    if len(vectors) != len(reference):
        raise SystemExit("Reference length mismatch")
    if any(v["i"] != r["i"] or v["name"] != r["name"] for v, r in zip(vectors, reference)):
        raise SystemExit("Reference inputs changed")
    actual = invoke(runner.resolve(), "--x87-golden", vectors)
    counts = collections.Counter()
    report.parent.mkdir(parents=True, exist_ok=True)
    with report.open("w") as f:
        for index, (v, r, a) in enumerate(zip(vectors, reference, actual)):
            g, fresh = v["o"], r["o"]
            if a == g == fresh:
                continue
            # Three independent comparisons. All 16 status bits, register
            # fields, tags, CW and exact ext80 values are kept. No tolerance.
            flags = {"golden_vs_hardware": g != fresh, "runtime_vs_golden": a != g,
                     "runtime_vs_hardware": a != fresh}
            for k, diff in flags.items():
                if diff:
                    counts[(v["name"], k)] += 1
            status = {"golden": g[2] if g else None, "hardware": fresh[2] if fresh else None,
                      "runtime": a[2] if a else None}
            record = {"index": index, "name": v["name"], "input": v["i"],
                      "pc_bits": (v["i"][3]>>8)&3, "rc_bits": (v["i"][3]>>10)&3,
                      "golden": g, "hardware": fresh, "runtime": a, "status_word": status,
                      "old_status_mask": v["status_mask"], "differences": flags,
                      "hardware_cpu": r["cpu"], "runtime_cpu": cpu_info}
            f.write(json.dumps(record)+"\n")
    for (mnemonic, kind), count in sorted(counts.items()):
        print(mnemonic, kind, count)
    print("Full x87 report:", report, "| vectors:", len(vectors))
    # A hardware-vs-golden mismatch is also a blocker, not an excuse to pass.
    return int(bool(counts))

if __name__ == "__main__":
    cpu_info = cpu()
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest="mode", required=True)
    cap = commands.add_parser("capture")
    cap.add_argument("golden", type=Path);cap.add_argument("dest", type=Path)
    cmp = commands.add_parser("compare")
    for key in ("golden", "live", "runner", "report"):
        cmp.add_argument(key, type=Path)
    args = parser.parse_args()
    if args.mode == "capture":
        capture(args.golden, args.dest)
    else:
        raise SystemExit(compare(args.golden, args.live, args.runner, args.report))
