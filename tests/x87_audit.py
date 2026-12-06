#!/usr/bin/env python3
"""Strict synthetic x87 audit. Never replaces committed goldens or masks a bit."""
import argparse
import collections
from fractions import Fraction
import gzip
import hashlib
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

def ext80_value(sig, exp):
    exponent = exp & 0x7fff
    if exponent == 0x7fff:
        raise ValueError("Nonfinite value is never tolerated")
    return (-1 if exp & 0x8000 else 1) * Fraction(sig) * Fraction(2) ** (max(1, exponent) - 16383 - 63)

def ext80_distance_ulps(gs, ge, as_, ae):
    # Use the finer spacing across a binade boundary, including denormals.
    unit = Fraction(2) ** (min(max(1, ge & 0x7fff), max(1, ae & 0x7fff)) - 16383 - 63)
    return abs(ext80_value(gs, ge) - ext80_value(as_, ae)) / unit

def expected_transcendental(case, v, g, a):
    if a is None or len(a) != len(g) or case["name"] != v["name"] or case["input"] != list(map(str, v["i"])):
        return False
    name = v["name"]
    if name not in {"fsin", "fcos", "fptan", "fpatan", "f2xm1", "fyl2x"}:
        return False
    result = 8 if name == "fptan" else 6
    diff = [[i, str(x), str(y)] for i, (x,y) in enumerate(zip(g,a)) if x != y]
    if diff != case["diff"] or any(i not in {2,result,result+1} for i,x,y in diff):
        return False
    if (g[2]^a[2]) & ~0x200:
        return False
    if g[2] != a[2]:
        # C1 is not globally masked. Only individually measured nearest-mode
        # approximation-dependent cases with independently checked direction.
        rc = (v["i"][3]>>10)&3
        error = Fraction(case.get("c1_arm_error_ulp","0"))
        if rc != 0 or not error or abs(error)>1 or bool(a[2]&0x200)!=(error>0) or not (a[2]&0x20):
            return False
    try:
        return (g[result+1]^a[result+1])&0x8000 == 0 and ext80_distance_ulps(g[result],g[result+1],a[result],a[result+1]) <= 1
    except ValueError:
        return False

# Two C1-only discrepancies: single instruction, exact ext80 operands,
# PC=53, RC=nearest, with identical numerical output on both architectures.
# ID 4358: FPTAN ST0=16975375416277436279*2**(-64), CW=0x027f.
# x86-64 (AMD) SW=0x2820; ARM64 SW=0x2a20; tangent sig=12118676103517383989, exp=0x3fff.
# ID 4547: F2XM1 ST0=15912071448570601368*2**(-64), CW=0x027f.
# x86-64 (AMD) SW=0x1820; ARM64 SW=0x1a20; sig=15095083976370768340, exp=0x3ffe.
# Intel may differ from AMD; its exact reference changes are separately versioned.
C1_MINIMAL = {
    4358: (45, 639, 6, 16975375416277436279, 16382, 10272, 10784, 8, 12118676103517383989, 16383),
    4547: (47, 639, 3, 15912071448570601368, 16382, 6176, 6688, 6, 15095083976370768340, 16382),
}

def verify_minimal(index,v,g,a):
    if index not in C1_MINIMAL:
        return True
    op,cw,top,sig,exp,gs,as_,i,rs,re = C1_MINIMAL[index]
    return (v["i"][0],*v["i"][3:7]) == (op,cw,top,sig,exp) and g[2]==gs and a[2]==as_ and g[i:i+2]==a[i:i+2]==[rs,re] and (gs^as_)==0x200

def hardware_profile(vectors, reference):
    policy=json.loads((ROOT/"golden/x87-hardware-profiles.json").read_text())
    identity=reference[0]["cpu"]
    if any(r["cpu"]!=identity for r in reference):
        raise SystemExit("Mixed hardware reference")

    changes=[[i,v["name"],v["i"],v["o"],r["o"]]
             for i,(v,r) in enumerate(zip(vectors,reference)) if v["o"]!=r["o"]]
    ids=[c[0] for c in changes]
    digest=hashlib.sha256(json.dumps(changes,separators=(",",":")).encode()).hexdigest()
    # All fields of every vector must match an independently captured
    # profile, including the exact ordered mismatch IDs and raw-data digest.
    # CPU model names are provenance, not correctness criteria: Intel Xeon
    # 8370C and 6975P-C independently reproduced the same 62 cases and hash.
    # An unknown result profile still fails, even on a known CPU model.
    profile=next((p for p in policy["profiles"]
                  if ids==p["ids"] and digest==p["sha256"]),None)
    ok=not changes or profile is not None
    print("Hardware identity:",identity,"| exact reference delta IDs:",ids,"| SHA256:",digest,"| known:",ok)
    return ok

def compare(golden, live, runner, report):
    vectors, reference = read(golden), read(live)
    if len(vectors) != len(reference):
        raise SystemExit("Reference length mismatch")
    if any(v["i"] != r["i"] or v["name"] != r["name"] for v, r in zip(vectors, reference)):
        raise SystemExit("Reference inputs changed")
    reference_ok=hardware_profile(vectors, reference)
    actual = invoke(runner.resolve(), "--x87-golden", vectors)
    counts = collections.Counter()
    policy = json.loads((ROOT/"golden/x87-arm64-known.json").read_text())
    arm=platform.machine() in ("aarch64","arm64")
    expected = {c["id"]: c for c in policy["cases"]} if arm else {}
    if len(expected) != (len(policy["cases"]) if expected else 0):
        raise SystemExit("Duplicate known-failure ID")
    accepted = set()
    unexpected = set()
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
            if arm:
                # ARM policy is tied to the immutable AMD golden, regardless
                # of which independently verified reference CPU was allocated.
                if a==g:
                    record["disposition"]="hardware-profile-difference"
                elif index in expected and expected_transcendental(expected[index],v,g,a) and verify_minimal(index,v,g,a):
                    accepted.add(index)
                    record["disposition"]="exact-known-transcendental"
                else:
                    unexpected.add(index)
                    record["disposition"]="unexpected-failure"
                if a is not None and a!=fresh:
                    i=8 if v["name"]=="fptan" else 6
                    try:
                        distance=ext80_distance_ulps(fresh[i],fresh[i+1],a[i],a[i+1])
                        if distance>1:unexpected.add(index)
                        record["fresh_distance_ulp"]=str(distance)
                    except (ValueError,IndexError):
                        unexpected.add(index)
            elif a==fresh:
                record["disposition"]="hardware-profile-difference"
            else:
                unexpected.add(index)
                record["disposition"]="unexpected-failure"
            if not reference_ok and g!=fresh:
                record["reference_profile_unverified"]=True
            f.write(json.dumps(record)+"\n")
            print("x87 case",index,v["name"],record["disposition"])
        for index in sorted(set(expected)-accepted):
            f.write(json.dumps({"index":index,"disposition":"missing-expected-failure"})+"\n")
    for (mnemonic, kind), count in sorted(counts.items()):
        print(mnemonic, kind, count)
    print("Full x87 report:", report, "| vectors:", len(vectors))
    missing=set(expected)-accepted
    print("Exact known IDs:",sorted(accepted),"| unexpected:",sorted(unexpected),"| missing:",sorted(missing))
    # Both extra and disappeared runtime divergences fail. The independent
    # hardware profile must also match its exact ID set AND full raw data hash.
    return int(bool(unexpected or missing or not reference_ok))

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
