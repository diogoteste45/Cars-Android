#!/usr/bin/env python3
"""Strict ordered trace comparison. Unknown API arguments cannot certify equivalence."""
import argparse
import itertools
from pathlib import Path
p=argparse.ArgumentParser()
p.add_argument("unicorn",type=Path)
p.add_argument("aot",type=Path)
a=p.parse_args()
with a.unicorn.open() as u,a.aot.open() as n:
    for i,(left,right) in enumerate(itertools.zip_longest(u,n),1):
        if left!=right:
            print(f"FIRST DIFFERENCE line={i}\nunicorn: {left!r}\naot: {right!r}")
            raise SystemExit(1)
        if left is not None and "?" in left.rstrip("\n").split("\t"):
            print(f"UNVERIFIED arguments at line {i}: {left.rstrip()}")
            raise SystemExit(2)
print("Trace files match; this does not establish that the menu was reached.")
