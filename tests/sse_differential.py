"""Differential SSE/SSE2 test of actual generated PE32 functions."""
import random
import re
import struct
import subprocess
import sys
from pathlib import Path
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ESP, UC_X86_REG_EFLAGS, UC_X86_REG_MXCSR
from unicorn.x86_const import UC_X86_REG_XMM0
forms = re.findall(r'X\("([^"]+)", "([0-9a-f]+)"\)', Path(__file__).with_name("sse_cases.inc").read_text())
rng = random.Random(0x610)
uc = Uc(UC_ARCH_X86, UC_MODE_32)
uc.mem_map(0, 4096)
uc.mem_map(0x400000, 4096)
lines, expected, labels = [], [], []
bitwise = {"movss","movaps","movups","movd","movq","movsd","movdqa","movdqu","movlps","movhps","xorps","andps","orps","andnps","pxor","paddd","unpcklps","shufps"}
bitwise.update({"movapd","movupd","movlpd","movhpd","andpd","orpd","xorpd","andnpd","pcmpeqd","psrlq","psllq","pshufd","pextrw","pinsrw"})
doubles = {"addpd","subpd","mulpd","divpd","addsd","subsd","mulsd","divsd","cvtsd2ss","cvttsd2si"}
def words(data):
    return list(struct.unpack("<4I", data))
def vector(name):
    if name in bitwise or name in {"cvtsi2ss","cvtsi2sd"}:
        return [rng.getrandbits(32) for _ in range(4)]
    values = [rng.choice([-1,1])*rng.randint(1,8192)/8 for _ in range(4)]
    if name == "sqrtss":
        values = [abs(x) for x in values]
    return words(struct.pack("<2d", *values[:2]) if name in doubles else struct.pack("<4f", *values))
for i,(name,code) in enumerate(forms):
    code = bytes.fromhex(code)
    addr = 0x400000 + 16*i
    uc.mem_write(addr, code)
    for trial in range(64):
        regs = [vector(name) for _ in range(8)]
        mem = vector(name)
        eax = rng.getrandbits(32)
        flags = rng.getrandbits(12)&0x8d5
        # Overflow, signed zero and NaNs where implemented on both host architectures.
        if name in {"cvttss2si","cvtss2si"} and trial<5:
            regs[1][0]=mem[0]=[0x4f000000,0xcf000000,0x7fc00000,0x7f800000,0x80000000][trial]
        if name in {"comiss","ucomiss"} and trial<5:
            regs[1][0]=mem[0]=[0x7fc00000,0x7f800001,0x80000000,0,regs[0][0]][trial]
        lines.append(" ".join(map(str,[i,flags,eax,*sum(regs,[]),*mem])))
        uc.reg_write(UC_X86_REG_EAX,eax)
        uc.reg_write(UC_X86_REG_EBX,128)
        uc.reg_write(UC_X86_REG_ESP,32)
        uc.reg_write(UC_X86_REG_EFLAGS,flags|0x202)
        uc.reg_write(UC_X86_REG_MXCSR,0x1f80)
        for j,v in enumerate(regs):
            uc.reg_write(UC_X86_REG_XMM0+j,int.from_bytes(struct.pack("<4I",*v),"little"))
        uc.mem_write(128,struct.pack("<4I",*mem))
        uc.emu_start(addr,addr+len(code),count=1)
        regs_out=[words(uc.reg_read(UC_X86_REG_XMM0+j).to_bytes(16,"little")) for j in range(8)]
        expected.append([uc.reg_read(UC_X86_REG_EAX),uc.reg_read(UC_X86_REG_EFLAGS)&0x8d5,*sum(regs_out,[]),*words(uc.mem_read(128,16))])
        labels.append((name,code.hex(),trial))
out=subprocess.run([sys.argv[1],"--sse"],input="\n".join(lines)+"\n",text=True,capture_output=True,check=True)
actual=[list(map(int,line.split())) for line in out.stdout.splitlines()]
assert len(actual)==len(expected),(len(actual),len(expected))
for label,a,e in zip(labels,actual,expected):
    if a!=e:
        raise SystemExit(f"SSE mismatch {label}: actual={a} expected={e}")
print(f"{len(actual)} estados SSE/SSE2 conferidos ({len(forms)} formas; 8 XMM, EAX, memória, EFLAGS definidos; MXCSR padrão, status FP não comparado)")
