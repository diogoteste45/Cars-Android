"""Differential test for generated ALU instructions, including x86 #DE."""
import random,re,struct,subprocess,sys
from pathlib import Path
from unicorn import Uc,UcError,UC_ARCH_X86,UC_MODE_32,UC_ERR_EXCEPTION
from unicorn.x86_const import UC_X86_REG_EAX,UC_X86_REG_EBX,UC_X86_REG_ECX,UC_X86_REG_EDX,UC_X86_REG_ESP,UC_X86_REG_EFLAGS
forms=re.findall(r'X\("([^"]+)", (\d+), "([0-9a-f]+)"\)',Path(__file__).with_name("alu_cases.inc").read_text())
rng=random.Random(0x610);uc=Uc(UC_ARCH_X86,UC_MODE_32);uc.mem_map(0,4096);uc.mem_map(0x400000,4096)
lines=[];expected=[];labels=[]
# A fresh emulator per fault-prone case prevents stale pending #DE from affecting the next instruction.
for i,(name,width,hexcode) in enumerate(forms):
    w=int(width);code=bytes.fromhex(hexcode);addr=0x400000+i*16;uc.mem_write(addr,code)
    mask=(1<<w)-1
    for j in range(160):
        eax,ecx,edx,data=(rng.getrandbits(32) for _ in range(4));flags=rng.getrandbits(12)&0x8d5
        if name in {"idiv","div"}:
            if j<80:
                val=rng.randrange(0,1<<(w-1))
                eax=(eax&~mask)|val;edx=0
                if w==8:eax&=~0xff00
            if j%10==0:ecx=data=0
            elif j%10==1:ecx=data=1
            elif j%10==2:ecx=data=mask
            if j==3:eax=0;edx=0x80000000;ecx=data=0xffffffff
        if name in {"shld","shrd"} and hexcode.endswith(("c8",)):ecx=(ecx&~31)|j%w
        lines.append(" ".join(map(str,[i,flags,eax,ecx,edx,data])))
        if name in {"idiv","div"}:
            uc=Uc(UC_ARCH_X86,UC_MODE_32);uc.mem_map(0,4096);uc.mem_map(0x400000,4096);uc.mem_write(addr,code)
        for reg,value in [(UC_X86_REG_EAX,eax),(UC_X86_REG_EBX,128),(UC_X86_REG_ECX,ecx),(UC_X86_REG_EDX,edx),(UC_X86_REG_ESP,32),(UC_X86_REG_EFLAGS,flags|0x202)]:
            uc.reg_write(reg,value)
        uc.mem_write(128,struct.pack("<I",data))
        fault=False
        try:uc.emu_start(addr,addr+len(code),count=1)
        except UcError as exc:
            if exc.errno!=UC_ERR_EXCEPTION or name not in {"idiv","div"}:raise
            fault=True
        fm=0x8d5
        if name.startswith("imul") or name=="mul":fm=0x801
        elif name in {"div","idiv"}:fm=0
        elif name in {"shld","shrd"}:
            count=(ecx&31) if hexcode.endswith("c8") else int(hexcode[-2:],16)
            fm=0x8d5 if count==0 else (0x8c5 if count==1 else 0xc5)
        expected.append((fault,[uc.reg_read(reg) for reg in (UC_X86_REG_EAX,UC_X86_REG_ECX,UC_X86_REG_EDX)],uc.reg_read(UC_X86_REG_EFLAGS)&fm,int.from_bytes(uc.mem_read(128,4),"little"),fm,[eax,ecx,edx,data]));labels.append((name,hexcode,j))
out=subprocess.run([sys.argv[1],"--alu-table"],input="\n".join(lines)+"\n",text=True,capture_output=True)
if out.returncode:raise SystemExit(out.stderr or str(out.returncode))
actual=[list(map(int,l.split())) for l in out.stdout.splitlines()]
assert len(actual)==len(expected)
faults=0
for label,a,e in zip(labels,actual,expected):
    fault,regs,flags,data,fm,original=e
    if fault:
        faults+=1
        if a[0] not in (0xc0000094,0xc0000095) or a[1:4]!=original[:3] or a[5]!=original[3]:
            raise SystemExit(f"guest division fault mismatch {label}: {a}")
    elif a[0]!=0 or a[1:4]!=regs or a[4]&fm!=flags or a[5]!=data:
        raise SystemExit(f"ALU mismatch {label}: {a} vs {e}")
print(f"{len(actual)} ALU states compared, {faults} expected guest #DE faults, {len(forms)} forms")
