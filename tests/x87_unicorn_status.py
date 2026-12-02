"""Compare Unicorn's complete x87 status word with hardware golden vectors."""
import argparse
from collections import Counter
import gzip
import json
from pathlib import Path
import struct

from unicorn import UC_ARCH_X86, UC_MODE_32, Uc, UcError
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_EFLAGS, UC_X86_REG_FPSW

from native_vectors import forms


def audit(path):
    uc = Uc(UC_ARCH_X86, UC_MODE_32)
    data, code = 0x1000, 0x4000
    uc.mem_map(data, 4096)
    uc.mem_map(code, 4096)
    start = code + 16
    setup = bytes.fromhex("0fae0d00100000")  # FXRSTOR [0x1000]
    uc.mem_write(code, setup)
    instruction_forms = forms("x87")
    for i, (_, opcode, _) in enumerate(instruction_forms):
        uc.mem_write(start + 16 * i, opcode)

    mismatches, masks, errors = Counter(), Counter(), Counter()
    samples = {}
    total = defined_differences = 0
    with gzip.open(path, "rt") as source:
        for line in source:
            vector = json.loads(line)
            i, flags, eax, cw, top, xs, xe, ys, ye, operand = vector["i"]
            name, opcode, _ = instruction_forms[i]
            total += 1
            state = bytearray(512)
            struct.pack_into("<HHB", state, 0, cw, top << 11, (1 << top) | (1 << ((top + 1) & 7)))
            struct.pack_into("<I", state, 24, 0x1F80)
            struct.pack_into("<QH", state, 32, xs, xe)
            struct.pack_into("<QH", state, 48, ys, ye)
            uc.mem_write(data, bytes(state))
            uc.mem_write(data + 640, struct.pack("<Q", operand))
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
    raise SystemExit(audit(parser.parse_args().vectors))
