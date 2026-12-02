#!/usr/bin/env python3
"""Generate from native inline assembly; replay identical serialized vectors on either architecture."""
import argparse
import collections
import gzip
import json
import math
import random
import re
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT=Path(__file__).resolve().parent
MASK=0x8d5
FAMILIES=("alu","sse","x87")
def forms(family):
    if family=="alu":
        return [(m,bytes.fromhex(h),int(w)) for m,w,h in re.findall(r'X\("([^"]+)", (\d+), "([0-9a-f]+)"\)',(ROOT/"alu_cases.inc").read_text())]
    if family=="sse":
        return [(m,bytes.fromhex(h),0) for m,h in re.findall(r'X\("([^"]+)", "([0-9a-f]+)"\)',(ROOT/"sse_cases.inc").read_text())]
    return [(m,bytes.fromhex(h),int(d)) for m,h,d in re.findall(r'X\("([^"]+)", "([0-9a-f]+)", (-?\d+)\)',(ROOT/"x87_cases.inc").read_text())]
def as_words(data):
    return list(struct.unpack("<4I",data))
def d64(x):
    return int.from_bytes(struct.pack("<d",x),"little")
def generate_inputs(family, instruction_forms=None):
    rng=random.Random(0x61087)
    edges=[0,1,0xffffffff,0x80000000,0x7fffffff,0x8000,0x7fff,0xff,0x80,0x7f]
    bitwise=set("movss movaps movups movd movq movsd movdqa movdqu movlps movhps xorps andps orps andnps pxor paddd unpcklps shufps movapd movupd movlpd movhpd andpd orpd xorpd andnpd pcmpeqd pmovmskb psubd psubq pmaxsw cvtdq2pd paddb psubb pcmpeqb pcmpeqw unpcklpd unpckhpd psrlq psllq pshufd pextrw pinsrw".split())
    doubles=set("addsd subsd mulsd divsd cvtsd2ss cvttsd2si cvtsd2si ucomisd addpd subpd mulpd divpd cmppd".split())
    scalar_edge=[0,0x80000000,0x00000001,0x007fffff,0x00800000,0x7f800000,0xff800000,0x7fc00001,0x7f800001,0x4f000000,0xcf000000,0x7f7fffff]
    double_edge=[0,0x8000000000000000,1,0xfffffffffffff,0x10000000000000,0x7ff0000000000000,0xfff0000000000000,0x7ff8000000000001,0x7ff0000000000001,0x41e0000000000000,0xc1e0000000000000,0x7fefffffffffffff]
    ext_edges=[(0,0),(0,0x8000),(1,0),(1,0x8000),(0x8000000000000000,0x3fff),(0x8000000000000000,0xbfff),(0x8000000000000000,0x7fff),(0x8000000000000000,0xffff),(0xc000000000000001,0x7fff),(0x8000000000000001,0x7fff),(0xffffffffffffffff,0x7ffe),(0x8000000000000000,1)]
    for i,(name,code,width) in enumerate(forms(family) if instruction_forms is None else instruction_forms):
        for j in range(160 if family=="alu" else 96 if family=="x87" else 64):
            flags=rng.getrandbits(12)&MASK
            if family=="alu":
                a,c,d,data=(rng.getrandbits(32) for _ in range(4))
                if j<len(edges):a=edges[j];c=edges[(j+3)%len(edges)];d=edges[(j+6)%len(edges)];data=edges[(j+1)%len(edges)]
                mask=(1<<width)-1
                if name in {"div","idiv"}:
                    if j<80:
                        a=(a&~mask)|rng.randrange(0,1<<(width-1));d=0
                        if width==8:a&=~0xff00
                    if j%10==0:c=data=0
                    elif j%10==1:c=data=1
                    elif j%10==2:c=data=mask
                    if j==3:a=0;d=0x80000000;c=data=0xffffffff
                fm=MASK
                if name.startswith("imul") or name=="mul":fm=0x801
                elif name in {"div","idiv"}:fm=0
                elif name in {"bt","bts","btr","btc"}:
                    fm=0x41
                    if code[-1]==3:c&=width-1 # keep the tested memory word inside the compared region
                elif name in {"shld","shrd"}:
                    if code[-1]==0xc8:
                        raw=[0,1,31,32,33,63,64,255][j%8] if j<32 else rng.randrange(256)
                        c=(c&~255)|raw
                        count=c&31
                    else:count=code[-1]&31
                    if count>width:continue # result and flags architecturally undefined
                    fm=MASK if count==0 else 0x8c5 if count==1 else 0xc5
                yield {"i":[i,flags,a,c,d,data],"name":name,"flag_mask":fm}
            elif family=="sse":
                mx=0x1f80|((j%4)<<13)
                def vec():
                    if name in bitwise or name in {"cvtsi2ss","cvtsi2sd"}:return [rng.getrandbits(32) for _ in range(4)]
                    v=[rng.choice([-1,1])*rng.randint(1,8192)/8 for _ in range(4)]
                    if name=="sqrtss":v=[abs(x) for x in v]
                    return as_words(struct.pack("<2d",*v[:2]) if name in doubles else struct.pack("<4f",*v))
                regs=[vec() for _ in range(8)];mem=vec();eax=rng.getrandbits(32)
                if name not in bitwise and name not in {"cvtsi2ss","cvtsi2sd"} and j<48:
                    edge=(j//4)%12
                    if name in doubles:
                        raw=double_edge[edge];regs[1][:2]=mem[:2]=[raw&0xffffffff,raw>>32]
                    else:regs[1][0]=mem[0]=scalar_edge[edge]
                yield {"i":[i,flags,mx,eax,*sum(regs,[]),*mem],"name":name,"flag_mask":MASK}
            else:
                pc=[0,2,3][j//32];rc=(j//8)%4;top=j%8;cw=0x007f|(pc<<8)|(rc<<10)
                # The exact 80-bit fields are generated directly, not via host double.
                if j%4==0:
                    x=ext_edges[(j//4)%len(ext_edges)];y=ext_edges[(j//4+4)%len(ext_edges)]
                elif j%4==1:
                    x=ext_edges[(j//4+7)%len(ext_edges)];y=(0x8000000000000000,0x3fff)
                else:
                    x=(0x8000000000000000|rng.getrandbits(63),0x3fff+rng.randrange(-3,3));y=(0x8000000000000000|rng.getrandbits(63),0x3fff+rng.randrange(-3,3))
                if name=="f2xm1" and x[1] not in (0,0x8000):x=(x[0],0x3ffe)
                data=d64(rng.randint(-32,32)/16)
                if name=="fild" or name.startswith("fi"):data=rng.getrandbits(64)
                if name=="fldcw":data=cw
                if name in {"fldenv","frstor"}:data=0x037f | ((top << 11) << 32)
                if name=="fbld":data=0x1234567890123456
                # TOP, exception flags and defined x87 conditions. C1 is checked on
                # ordinary rounded arithmetic; transcendental C2 is checked for range.
                sm=0x383f
                if name in {"fcom","fcomp","fcompp","fucompp","ficom","ficomp"}:sm|=0x4500
                elif name=="fxam":sm|=0x4700
                elif name in {"fsin","fcos","fptan"}:sm|=0x400
                if name in {"fadd","faddp","fsub","fsubr","fsubp","fsubrp","fmul","fmulp","fdiv","fdivr","fdivp","fdivrp","fsqrt","frndint","fistp","fst","fstp","fiadd","fimul","fisub","fisubr","fidiv","fidivr"}:sm|=0x200
                yield {"i":[i,flags,rng.getrandbits(32),cw,top,x[0],x[1],y[0],y[1],data],"name":name,"flag_mask":MASK,"status_mask":sm}
def invoke(exe,mode,vectors):
    inp="".join(" ".join(map(str,v["i"]))+"\n" for v in vectors)
    result=subprocess.run([str(exe),mode],input=inp,text=True,capture_output=True)
    if result.returncode:raise SystemExit(f"{mode} failed {result.returncode}: {result.stderr[-2500:]}")
    rows=[None if line.startswith("TRAP") else list(map(int,line.split())) for line in result.stdout.splitlines()]
    if len(rows)!=len(vectors):raise SystemExit(f"{mode}: {len(rows)} results for {len(vectors)} inputs")
    return rows
def generate(output):
    output.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        tmp=Path(tmp);exe=tmp/"oracle"
        with (tmp/"native_cases_generated.inc").open("w") as f:
            for offset,family in enumerate(FAMILIES):
                for i,(_,code,_) in enumerate(forms(family)):
                    f.write(f'NATIVE({offset*1000+i}, ".byte '+",".join(f"0x{x:02x}" for x in code)+'")\n')
        subprocess.run(["g++","-std=c++20","-O2","-fno-omit-frame-pointer","-mno-red-zone","-I",str(tmp),str(ROOT/"native_oracle.cpp"),"-o",str(exe)],check=True)
        for family in FAMILIES:
            vectors=list(generate_inputs(family))
            rows=invoke(exe,family,vectors)
            with (output/(family+".jsonl.gz")).open("wb") as raw:
                with gzip.GzipFile(filename="",mode="wb",fileobj=raw,mtime=0) as gz:
                    for v,row in zip(vectors,rows):
                        v["o"]=row
                        gz.write((json.dumps(v,separators=(",",":"))+"\n").encode())
            print(f"{family}: {len(rows)} native golden vectors",flush=True)
def replay(directory,runner,families):
    failed=False
    for family in families:
        with gzip.open(directory/(family+".jsonl.gz"),"rt") as f:vectors=[json.loads(line) for line in f]
        actual=invoke(runner,{"alu":"--alu-table","sse":"--sse-golden","x87":"--x87-golden"}[family],vectors)
        errors=collections.Counter();faults=0;examples=[]
        for v,a in zip(vectors,actual):
            e=v["o"];m=v["flag_mask"]
            if family=="alu":
                if e[0]:
                    faults+=1
                    # Native #DE does not distinguish zero vs overflow. Both typed
                    # guest exceptions are valid; registers and memory must not change.
                    ok=a is not None and a[0] in (0xc0000094,0xc0000095) and a[1:4]==v["i"][2:5] and a[5]==v["i"][5]
                else:ok=a is not None and a[0]==0 and a[1:4]==e[1:4] and (a[4]^e[4])&m==0 and a[5:]==e[5:]
            elif family=="sse":
                ok=a is not None and len(a)==len(e) and a[0]==e[0] and (a[1]^e[1])&m==0 and a[2:]==e[2:]
            else:
                ok=a is not None and len(a)==len(e) and a[0]==e[0] and (a[1]^e[1])&m==0 and (a[2]^e[2])&v["status_mask"]==0 and a[3:]==e[3:]
            if not ok:
                errors[v["name"]]+=1
                if len(examples)<256:examples.append({"name":v["name"],"input":v["i"],"native":e,"actual":a})
        print(f"{family}: {len(vectors)-sum(errors.values())}/{len(vectors)} match; guest #DE vectors {faults}; divergences {dict(errors)}",flush=True)
        for ex in examples:print(json.dumps(ex),flush=True)
        failed|=bool(errors)
    return int(failed)
if __name__=="__main__":
    p=argparse.ArgumentParser();p.add_argument("action",choices=["generate","replay"]);p.add_argument("directory",type=Path);p.add_argument("--runner",type=Path);p.add_argument("--family",choices=FAMILIES,action="append");args=p.parse_args()
    if args.action=="generate":generate(args.directory)
    else:
        if not args.runner:p.error("--runner required")
        raise SystemExit(replay(args.directory,args.runner.resolve(),args.family or FAMILIES))
