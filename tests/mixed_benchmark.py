"""Synthetic x86 block cost only. Never loads a game, PE or protection."""
import platform,statistics,time
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_EAX,UC_X86_REG_ECX,UC_X86_REG_EDX,UC_X86_REG_EBX,UC_X86_REG_ESP,UC_X86_REG_EBP,UC_X86_REG_ESI,UC_X86_REG_EDI,UC_X86_REG_EFLAGS,UC_X86_REG_XMM0,UC_X86_REG_MXCSR
regs=[UC_X86_REG_EAX,UC_X86_REG_ECX,UC_X86_REG_EDX,UC_X86_REG_EBX,UC_X86_REG_ESP,UC_X86_REG_EBP,UC_X86_REG_ESI,UC_X86_REG_EDI,UC_X86_REG_EFLAGS,UC_X86_REG_MXCSR]+list(range(UC_X86_REG_XMM0,UC_X86_REG_XMM0+8))
u=Uc(UC_ARCH_X86,UC_MODE_32);base=0x10000;u.mem_map(base,4096)
print("Host:",platform.machine(),"; Python API; warm cache; no memory/SEH/x87 sync")
for n in (32,128,512):
    # Unrolled ADD EAX,1. Fixed code per synthetic block; no game data.
    addr=base
    code=b"\x83\xc0\x01"*n;u.mem_write(addr,code)
    u.ctl_remove_cache(addr,addr+len(code))
    state=[0]*len(regs);state[4]=base+4092;state[8]=0x202;state[9]=0x1f80
    def once():
        for r,v in zip(regs,state):u.reg_write(r,v)
        u.emu_start(addr,addr+len(code),count=n)
        for i,r in enumerate(regs):state[i]=u.reg_read(r)
    for _ in range(100):once()
    samples=[]
    for _ in range(7):
        t=time.perf_counter_ns()
        for _ in range(1000):once()
        samples.append((time.perf_counter_ns()-t)/1000/1000)
    print(f"{n} instructions: median {statistics.median(samples):.3f} us/call; min {min(samples):.3f}; max {max(samples):.3f}")
