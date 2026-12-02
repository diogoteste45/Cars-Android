"""Compare Unicorn's complete x87 status word with hardware golden vectors."""
import argparse
from collections import Counter
import gzip
import json
from pathlib import Path
import struct
import subprocess
import tempfile

from unicorn import UC_ARCH_X86, UC_MODE_32, Uc, UcError
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_EFLAGS, UC_X86_REG_FPSW

from native_vectors import ROOT, forms, generate_inputs, invoke


# Waiting aliases use FWAIT plus the corresponding FN encoding. These forms
# are kept separate from the generated-code replay manifest.
EXTRA = """
fbld df23
fbstp df33
fcmovb dac1
fcmove dac9
fcmovbe dad1
fcmovu dad9
fcmovnb dbc1
fcmovne dbc9
fcmovnbe dbd1
fcmovnu dbd9
fcomi dbf1
fdecstp d9f6
ffree ddc1
ffreep dfc1
fincstp d9f7
fist df13
fisttp db0b
fldenv d923
fldl2e d9ea
fldl2t d9e9
fldlg2 d9ec
fldln2 d9ed
fldpi d9eb
fnclex dbe2
fninit dbe3
fnop d9d0
fnsave dd33
fnstenv d933
fprem d9f8
fprem1 d9f5
frstor dd23
fsincos d9fb
ftst d9e4
fucom dde1
fucomi dbe9
fucomp dde9
fucompp dae9
fxtract d9f4
fyl2xp1 d9f9
"""


def hardware_vectors(instruction_forms):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        manifest = root / "native_cases_generated.inc"
        manifest.write_text("".join(
            f'NATIVE({2000 + i}, ".byte ' + ",".join(f"0x{b:02x}" for b in code) + '")\n'
            for i, (_, code, _) in enumerate(instruction_forms)
        ))
        oracle = root / "oracle"
        subprocess.run(["g++", "-std=c++20", "-O2", "-fno-omit-frame-pointer", "-mno-red-zone",
                        "-I", directory, str(ROOT / "native_oracle.cpp"), "-o", str(oracle)], check=True)
        vectors = list(generate_inputs("x87", instruction_forms))
        rows = invoke(oracle, "x87", vectors)
        for vector, row in zip(vectors, rows):
            vector["o"] = row
        return vectors


def audit(instruction_forms, vectors):
    uc = Uc(UC_ARCH_X86, UC_MODE_32)
    data, code = 0x1000, 0x4000
    uc.mem_map(data, 4096)
    uc.mem_map(code, 4096)
    start = code + 16
    setup = bytes.fromhex("0fae0d00100000")  # FXRSTOR [0x1000]
    uc.mem_write(code, setup)
    for i, (_, opcode, _) in enumerate(instruction_forms):
        uc.mem_write(start + 16 * i, opcode)

    mismatches, masks, errors = Counter(), Counter(), Counter()
    samples = {}
    total = defined_differences = 0
    for vector in vectors:
        i, flags, eax, cw, top, xs, xe, ys, ye, operand = vector["i"]
        name, opcode, _ = instruction_forms[i]
        total += 1
        state = bytearray(512)
        struct.pack_into("<HHB", state, 0, cw, top << 11, (1 << top) | (1 << ((top + 1) & 7)))
        struct.pack_into("<I", state, 24, 0x1F80)
        struct.pack_into("<QH", state, 32, xs, xe)
        struct.pack_into("<QH", state, 48, ys, ye)
        uc.mem_write(data, bytes(state))
        uc.mem_write(data + 640, struct.pack("<Q", operand) + bytes(120))
        uc.reg_write(UC_X86_REG_EAX, eax)
        uc.reg_write(UC_X86_REG_EBX, data + 640)
        uc.reg_write(UC_X86_REG_EFLAGS, flags | 0x202)
        pc = start + 16 * i
        try:
            uc.emu_start(code, code + len(setup), count=1)
            uc.emu_start(pc, pc + len(opcode), count=1)
        except UcError as exc:
            errors[(name, str(exc))] += 1
            continue
        actual = uc.reg_read(UC_X86_REG_FPSW) & 0xFFFF
        expected = vector["o"][2]
        diff = actual ^ expected
        if diff:
            defined_differences += bool(diff & (vector["status_mask"] | 0x40))
            mismatches[(name, opcode.hex())] += 1
            masks[diff] += 1
            samples.setdefault(name, (expected, actual, vector["status_mask"]))
    print(f"forms={len(instruction_forms)} vectors={total} exact={total - sum(mismatches.values()) - sum(errors.values())}"
          f" mismatches={sum(mismatches.values())} defined_mismatches={defined_differences}"
          f" emulator_errors={sum(errors.values())}")
    for name, count in sorted(mismatches.items()):
        print(f"{name[0]} {name[1]} mismatches={count}")
    for name, (expected, actual, mask) in sorted(samples.items()):
        print(f"example {name} hardware={expected:04x} unicorn={actual:04x} defined_mask={mask:04x}")
    print("status_xor_counts", " ".join(f"{mask:04x}={count}" for mask, count in sorted(masks.items())))
    for (name, error), count in sorted(errors.items()):
        print(f"error {name} {count} {error}")
    return bool(mismatches or errors)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("vectors", type=Path)
    parser.add_argument("--extended", action="store_true", help="Audit additional hardware-generated forms")
    args = parser.parse_args()
    with gzip.open(args.vectors, "rt") as source:
        errors = audit(forms("x87"), (json.loads(line) for line in source))
    if args.extended:
        extra_forms = [(name, bytes.fromhex(opcode), 0)
                       for name, opcode in map(str.split, EXTRA.strip().splitlines())]
        errors |= audit(extra_forms, hardware_vectors(extra_forms))
    raise SystemExit(errors)
