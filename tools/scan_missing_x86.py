#!/usr/bin/env python3
"""Scan PE32 executable sections locally against the direct interpreter."""
import argparse
import csv
from itertools import islice
from pathlib import Path
import subprocess
import sys

from capstone import Cs, CS_ARCH_X86, CS_MODE_32
import pefile


def scan(exe, classifier, writer):
    decoder = Cs(CS_ARCH_X86, CS_MODE_32)
    decoder.skipdata = True
    pe = pefile.PE(str(exe), fast_load=True)
    if pe.FILE_HEADER.Machine != 0x14C or pe.OPTIONAL_HEADER.Magic != 0x10B:
        raise ValueError("expected an x86 PE32 image")
    writer.writerow(("section", "rva", "bytes", "size", "instruction", "form"))
    for section in pe.sections:
        if not section.Characteristics & 0x20000000:
            continue
        name = section.Name.rstrip(b"\0").decode("ascii", errors="replace")
        data = section.get_data(ignore_padding=True)
        decoded = decoder.disasm(data, section.VirtualAddress)
        while batch := list(islice(decoded, 8192)):
            instructions = [ins for ins in batch if ins.id]
            results = subprocess.run(
                [str(classifier.resolve()), "--classify-direct-forms"],
                input="".join(ins.bytes.hex() + "\n" for ins in instructions),
                capture_output=True, text=True, check=True,
            ).stdout.splitlines()
            if len(results) != len(instructions):
                raise ValueError("classifier returned an unexpected number of rows")
            forms = iter(results)
            for ins in batch:
                form = next(forms) if ins.id else "capstone-undecoded"
                if form != "supported":
                    writer.writerow((name, f"0x{ins.address:08x}", ins.bytes.hex(),
                                     ins.size, f"{ins.mnemonic} {ins.op_str}".strip(), form))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("--carsrecomp", required=True, type=Path)
    args = parser.parse_args()
    scan(args.exe, args.carsrecomp, csv.writer(sys.stdout, delimiter="\t", lineterminator="\n"))
