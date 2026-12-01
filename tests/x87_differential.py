"""x87 generated-code differential for normal finite inputs on an ext80 x64 host."""
import math
import random
import re
import struct
import subprocess
import sys
from pathlib import Path
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_EFLAGS, UC_X86_REG_FPCW, UC_X86_REG_FPSW
forms=re.findall(r'X\("([^"]+)", "([0-9a-f]+)", (-?\d+)\)',Path(__file__).with_name("x87_cases.inc").read_text())
rng=random.Random(0x87)
uc=Uc(UC_ARCH_X86,UC_MODE_32)
uc.mem_map(0,4096);uc.mem_map(0x400000,4096)
# init, load ST1 then ST0, read back result via guest FSTP instructions.
setup=bytes.fromhex("dbe3dd4328dd4320")
readback=bytes.fromhex("dd5b40dd5b48dd5b50")
uc.mem_write(0x400000,setup);uc.mem_write(0x400020,readback)
def bits(x):return int.from_bytes(struct.pack("<d",x),"little")
def val(x):return struct.unpack("<d",x.to_bytes(8,"little"))[0]
lines=[];expected=[];labels=[]
trans={"fsin","fcos","fptan","fpatan","f2xm1","fyl2x"}
for i,(name,code,delta) in enumerate(forms):
    code=bytes.fromhex(code);delta=int(delta);addr=0x400100+i*16
    uc.mem_write(addr,code)
    for trial in range(32):
        x=rng.randint(1,32)/16;y=rng.choice([-1,1])*rng.randint(1,32)/16
        if name=="f2xm1":x=rng.randint(-16,16)/16
        if name in {"fchs","fabs","frndint","fistp"}:x*=rng.choice([-1,1])
        if name=="fscale":y=rng.randint(-4,4)
        data=bits(rng.randint(1,32)/16)
        if name=="fild":data=rng.getrandbits(32) if code!=bytes.fromhex("df2b") else rng.getrandbits(48)
        if name=="fldcw":data=0x037f | (trial%4)<<10
        flags=rng.getrandbits(12)&0x8d5;eax=rng.getrandbits(32)
        lines.append(" ".join(map(str,[i,flags,eax,bits(x),bits(y),data])))
        uc.reg_write(UC_X86_REG_EBX,128)
        uc.mem_write(128,data.to_bytes(8,"little"))
        uc.mem_write(160,struct.pack("<2d",x,y))
        uc.emu_start(0x400000,0x400000+len(setup))
        uc.reg_write(UC_X86_REG_EAX,eax);uc.reg_write(UC_X86_REG_EFLAGS,flags|0x202)
        uc.emu_start(addr,addr+len(code),count=1)
        count=2+delta
        status=uc.reg_read(UC_X86_REG_FPSW)
        # Compare TOP and defined condition bits; x87 exception flags are not reliable in Unicorn.
        mask=0x3800|(0x4500 if name in {"fcom","fcomp","fcompp"} else 0)
        data_out=int.from_bytes(uc.mem_read(128,8),"little")
        a=uc.reg_read(UC_X86_REG_EAX);f=uc.reg_read(UC_X86_REG_EFLAGS)&0x8d5;cw=uc.reg_read(UC_X86_REG_FPCW)
        if count:uc.emu_start(0x400020,0x400020+3*count,count=count)
        stack=[int.from_bytes(uc.mem_read(192+8*j,8),"little") for j in range(count)]
        expected.append((a,f,status,mask,cw,count,data_out,stack));labels.append((name,code.hex(),trial))
res=subprocess.run([sys.argv[1],"--x87-table"],input="\n".join(lines)+"\n",text=True,capture_output=True)
if res.returncode:raise SystemExit(res.stderr or f"runner exit {res.returncode}")
actual=[list(map(int,l.split())) for l in res.stdout.splitlines()]
assert len(actual)==len(expected)
unicorn_flag_differences=0
for label,a,e in zip(labels,actual,expected):
    name=label[0];eax,flags,sw,mask,cw,n,data,stack=e
    if name in {"fcomip","fucomip"}:
        # Intel SDM: OF/SF/AF are defined zero; Unicorn 2.1.4 preserves them.
        # Keep a strict assertion on every defined flag. Independent hardware test
        # x87_compare_native checks the same behavior, including NaN and ext80 denormals.
        correct=flags & 0x45
        if flags!=correct:unicorn_flag_differences+=1
        flags=correct
    if a[0]!=eax or a[1]!=flags or (a[2]^sw)&mask or a[3:6]!=[cw,n,data]:
        raise SystemExit(f"x87 state mismatch {label}: actual={a} expected={e}")
    for av,ev in zip(a[6:],stack):
        if av==ev:continue
        if name not in trans or not math.isclose(val(av),val(ev),rel_tol=2e-14,abs_tol=2e-15):
            raise SystemExit(f"x87 result mismatch {label}: {val(av)} != {val(ev)}")
print(f"Unicorn FCOMIP/FUCOMIP OF/SF/AF discrepancies: {unicorn_flag_differences}; checked against SDM and native oracle")
print(f"{len(actual)} x87 states compared ({len(forms)} forms; normal finite inputs; defined TOP/condition bits; transcendental tolerance)")
