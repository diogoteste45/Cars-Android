import random
import subprocess
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_EFLAGS, UC_X86_REG_ESP

FORMAS = ["803bff","66833bff","833bff","3823","663903","3903","f60380","66f7030080","f70300000080","8423","668503","8503","800b80","66830b80","830b80","0823","660903","0903"]
rng = random.Random(86)
uc = Uc(UC_ARCH_X86, UC_MODE_32)
uc.mem_map(0, 4096)
uc.mem_map(0x400000, 4096)
entradas = []
esperados = []
for forma, hexcode in enumerate(FORMAS):
    codigo = bytes.fromhex(hexcode)
    endereco = 0x400000 + forma * 16
    uc.mem_write(endereco, codigo)
    casos = [(0x80008080, valor) for valor in
             (0, 0xff, 0xffff, 0xffffffff, 0x80000000, 0x7fffffff, 0x8000, 0x80)]
    casos += [(rng.getrandbits(32), rng.getrandbits(32)) for _ in range(256)]
    for eax, dado in casos:
        flags = rng.randrange(4096) & 0x8d5
        entradas.append(f"{forma} {eax} {dado} {flags}")
        uc.reg_write(UC_X86_REG_EAX, eax)
        uc.reg_write(UC_X86_REG_EBX, 101)
        uc.reg_write(UC_X86_REG_ESP, 32)
        uc.reg_write(UC_X86_REG_EFLAGS, flags | 2)
        uc.mem_write(101, dado.to_bytes(4, "little"))
        uc.emu_start(endereco, endereco + len(codigo))
        mascara = 0x8d5 if forma < 6 else 0x8c5
        esperados.append((mascara, (uc.reg_read(UC_X86_REG_EAX),
                          int.from_bytes(uc.mem_read(101, 4), "little"),
                          uc.reg_read(UC_X86_REG_EFLAGS) & mascara,
                          uc.reg_read(UC_X86_REG_EBX), uc.reg_read(UC_X86_REG_ESP) + 4)))

saida = subprocess.run([sys.argv[1], "--flags-memoria"], input="\n".join(entradas),
                       text=True, check=True, capture_output=True).stdout.splitlines()
if len(saida) != len(esperados):
    raise SystemExit(f"Resultados incompletos: {len(saida)}/{len(esperados)}")
for entrada, linha, (mascara, esperado) in zip(entradas, saida, esperados):
    eax, dado, flags, ebx, esp = map(int, linha.split())
    obtido = (eax, dado, flags & mascara, ebx, esp)
    if obtido != esperado:
        raise SystemExit(f"Divergência: {entrada}; esperado={esperado}; obtido={obtido}")
print(f"{len(saida)} estados conferidos contra Unicorn")
