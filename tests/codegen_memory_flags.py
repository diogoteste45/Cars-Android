import random
import subprocess
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_EFLAGS, UC_X86_REG_ESP, UC_X86_REG_FS, UC_X86_REG_GDTR
from unicorn.x86_const import UC_X86_REG_ECX, UC_X86_REG_ESI, UC_X86_REG_EDI, UC_X86_REG_EIP, UC_X86_REG_EDX, UC_X86_REG_EBP

FORMAS = ["803bff","66833bff","833bff","3823","663903","3903","f60380","66f7030080","f70300000080","8423","668503","8503","800b80","66830b80","830b80","0823","660903","0903","64a100000000","64a300000000","648d439b","648f0500000000","8f0424","80237f","662103","832300","3023","668333ff","3103","8003ff","662903","8313ff","831bff","8323ff","fe03","66ff03","ff03","fe0b","66ff0b","ff0b","f61b","66f71b","f71b","f613","66f713","f713","fec4","f6d4","f3a5","f3aa","f3a6","f2ae","66ad","6061","66606661","9c58","509d","9f","9e","f0ff0b","f0668303ff","f08313ff","f08023ff","8623","668703","8703","d3c8","d2c0","66d3d8","d3d0","0fa3c8","0fbae8a1","660fb3c8","0fbaf8ff","f390","e200","e100","e000","c0e003","66c1e81f","d3f8","c02b03","66d33b","d30b","0fbcc0","660fbd03","f00fc103","660fc103","0fc0e0","f00fb10b","660fb1c8","0fb00b","0fc8","0fcb"]
rng = random.Random(86)
uc = Uc(UC_ARCH_X86, UC_MODE_32)
uc.mem_map(0, 4096)
uc.mem_map(0x400000, 4096)
# Descritor de dados de 32 bits com base 64 para o seletor FS.
gdt = 0x500000
uc.mem_map(gdt, 4096)
descritor_fs = 0x004093000040ffff
uc.mem_write(gdt + 8, descritor_fs.to_bytes(8, "little"))
uc.reg_write(UC_X86_REG_GDTR, (0, gdt, 15, 0))
uc.reg_write(UC_X86_REG_FS, 8)
entradas = []
esperados = []
for forma, hexcode in enumerate(FORMAS):
    codigo = bytes.fromhex(hexcode)
    endereco = 0x400000 + forma * 16
    uc.mem_write(endereco, codigo)
    casos = [(0x80008080, valor) for valor in
             (0, 0xff, 0xffff, 0xffffffff, 0x80000000, 0x7fffffff, 0x8000, 0x80)]
    casos += [(rng.getrandbits(32), rng.getrandbits(32)) for _ in range(256)]
    endereco_dado = 36 if forma == 22 else 64 if 18 <= forma <= 21 else 104 if forma >= 59 else 101
    for eax, dado in casos:
        if forma == 56:
            eax = (eax & 0x240cd5) | 0x202
        flags = rng.randrange(4096) & 0x8d5
        entradas.append(f"{forma} {eax} {dado} {flags}")
        uc.reg_write(UC_X86_REG_EAX, eax)
        uc.reg_write(UC_X86_REG_EBX, 104 if forma >= 59 else 101)
        uc.reg_write(UC_X86_REG_ESP, 32)
        uc.reg_write(UC_X86_REG_EDX, 0)
        uc.reg_write(UC_X86_REG_EBP, 0)
        uc.mem_write(0, bytes(32))
        uc.reg_write(UC_X86_REG_ESI, 101)
        uc.reg_write(UC_X86_REG_EDI, 125)
        uc.reg_write(UC_X86_REG_ECX, (eax >> 8) & (63 if 66 <= forma <= 73 or forma >= 78 else 3))
        uc.reg_write(UC_X86_REG_EFLAGS, flags | 0x202 | (((eax >> 10) & 1) << 10))
        uc.mem_write(117, bytes(20))
        uc.mem_write(93, bytes(16))
        uc.mem_write(125, (eax ^ (0xffffffff if eax & 0x800 else 0)).to_bytes(4, "little"))
        uc.mem_write(endereco_dado, dado.to_bytes(4, "little"))
        if forma in (21, 22):
            uc.mem_write(32, eax.to_bytes(4, "little"))
        uc.emu_start(endereco, endereco + len(codigo))
        mascara = 0x8d5 if forma < 6 or 18 <= forma <= 22 or 29 <= forma <= 32 or (forma >= 34 and forma != 62) else 0x8c5
        if 66 <= forma <= 69 and ((eax >> 8) & 31) > 1:
            mascara &= ~0x800
        if 70 <= forma <= 73:
            mascara = 0x41
        if 78 <= forma <= 82:
            contagem = {78: 3, 79: 31, 81: 3}.get(forma, (eax >> 8) & 31)
            if contagem:
                mascara &= ~0x10
                if contagem > 1:
                    mascara &= ~0x800
                if forma == 79:
                    mascara &= ~1
        if forma == 83 and ((eax >> 8) & 31) > 1:
            mascara &= ~0x800
        if 84 <= forma <= 85:
            mascara = 0x40
        esperados.append((mascara, (uc.reg_read(UC_X86_REG_EAX),
                          int.from_bytes(uc.mem_read(endereco_dado, 4), "little"),
                          uc.reg_read(UC_X86_REG_EFLAGS) & mascara,
                          uc.reg_read(UC_X86_REG_EBX), uc.reg_read(UC_X86_REG_ESP) + 4,
                          uc.reg_read(UC_X86_REG_ESI), uc.reg_read(UC_X86_REG_EDI),
                          uc.reg_read(UC_X86_REG_ECX), (uc.reg_read(UC_X86_REG_EFLAGS) >> 10) & 1,
                          *(int.from_bytes(uc.mem_read(pos, 4), "little") for pos in (125, 121, 129, 117, *range(0, 32, 4))))))

saida = subprocess.run([sys.argv[1], "--flags-memoria"], input="\n".join(entradas),
                       text=True, check=True, capture_output=True).stdout.splitlines()
if len(saida) != len(esperados):
    raise SystemExit(f"Resultados incompletos: {len(saida)}/{len(esperados)}")
for entrada, linha, (mascara, esperado) in zip(entradas, saida, esperados):
    eax, dado, flags, ebx, esp, *estado_extra = map(int, linha.split())
    forma, entrada_eax, entrada_dado, _ = map(int, entrada.split())
    if (forma == 84 and entrada_eax == 0) or (forma == 85 and not entrada_dado & 0xffff):
        eax = esperado[0]  # O destino de BSF/BSR indefinido para zero não entra na comparação.
    obtido = (eax, dado, flags & mascara, ebx, esp, *estado_extra)
    if obtido != esperado:
        raise SystemExit(f"Divergência: {entrada}; esperado={esperado}; obtido={obtido}")
print(f"{len(saida)} estados conferidos contra Unicorn")

# O salto indireto reutiliza o endereço de retorno original.
uc.mem_map(0x401000, 4096)
uc.mem_write(0x400800, bytes.fromhex("ff23"))
uc.mem_write(0x4010a0, bytes.fromhex("b829000000c3"))
uc.reg_write(UC_X86_REG_EBX, 101)
uc.reg_write(UC_X86_REG_ESP, 32)
uc.mem_write(32, (0x400ff0).to_bytes(4, "little"))
uc.mem_write(101, (0x4010a0).to_bytes(4, "little"))
uc.emu_start(0x400800, 0x400ff0)
esperado = [uc.reg_read(reg) for reg in (UC_X86_REG_EAX, UC_X86_REG_EIP, UC_X86_REG_ESP, UC_X86_REG_EBX)]
obtido = list(map(int, subprocess.check_output([sys.argv[1], "--salto-memoria"]).split()))
if obtido != esperado:
    raise SystemExit(f"JMP em memória divergiu: esperado={esperado}; obtido={obtido}")
print("JMP em memória conferido contra Unicorn")

# A identidade CPUID é a do perfil virtual do CARS, independente da CPU usada pelo Unicorn.
cpu = subprocess.check_output([sys.argv[1], "--cpu"], text=True).splitlines()
esperado = [
    (1, int.from_bytes(b"CARSR", "little"), int.from_bytes(b"pCPU", "little"),
     int.from_bytes(b"ecom", "little"), 1, 1, 36),
    (0x600, 0, 0, (1 << 4) | (1 << 15), 1, 1, 36),
    (0x80000000, 0, 0, 0, 1, 1, 36),
    (0, 0, 0, 0, 1, 1, 36),
]
if [tuple(map(int, line.split())) for line in cpu] != esperado:
    raise SystemExit(f"Perfil CPUID divergente: {cpu}")
print("Perfil CPUID e monotonicidade de RDTSC conferidos")

# O callee troca o retorno em [ESP] e segue para outro destino.
uc.mem_write(0x401340, bytes.fromhex("e80b000000b8adde0000c3"))
uc.mem_write(0x401350, bytes.fromhex("c7042460134000c3"))
uc.mem_write(0x401360, bytes.fromhex("b82a000000c3"))
uc.reg_write(UC_X86_REG_ESP, 32)
uc.mem_write(32, (0x400ff0).to_bytes(4, "little"))
uc.emu_start(0x401340, 0x400ff0)
esperado = [uc.reg_read(reg) for reg in (UC_X86_REG_EAX, UC_X86_REG_EIP, UC_X86_REG_ESP)]
obtido = list(map(int, subprocess.check_output([sys.argv[1], "--retorno-redirecionado"]).split()))
if obtido != esperado:
    raise SystemExit(f"RET redirecionado divergiu: esperado={esperado}; obtido={obtido}")
print("RET redirecionado conferido contra Unicorn")

# Dividir blocos na descoberta deve preservar quedas, JMP e ambos os lados de Jcc.
uc.mem_write(0x401368, bytes.fromhex("90b82b000000c3"))
uc.mem_write(0x401378, bytes.fromhex("ebef"))
uc.mem_write(0x401380, bytes.fromhex("74e7b82c000000c3"))
esperado = []
for entrada, zf in ((0x401368, 0), (0x401378, 0), (0x401380, 0), (0x401380, 1)):
    uc.reg_write(UC_X86_REG_EFLAGS, 0x202 | (zf << 6))
    uc.reg_write(UC_X86_REG_ESP, 32)
    uc.mem_write(32, (0x400ff0).to_bytes(4, "little"))
    uc.emu_start(entrada, 0x400ff0)
    esperado.append([uc.reg_read(reg) for reg in (UC_X86_REG_EAX, UC_X86_REG_EIP, UC_X86_REG_ESP)] +
                    [(uc.reg_read(UC_X86_REG_EFLAGS) >> 6) & 1])
obtido = [list(map(int, line.split())) for line in subprocess.check_output(
    [sys.argv[1], "--blocos-separados"], text=True).splitlines()]
if obtido != esperado:
    raise SystemExit(f"Transferência entre blocos divergiu: esperado={esperado}; obtido={obtido}")
print("Continuação entre blocos conferida contra Unicorn")

# x87 no host x64: compara double armazenado, status após FCOMP e pilha.
import struct
from unicorn.x86_const import UC_X86_REG_FPCW, UC_X86_REG_FPSW, UC_X86_REG_FPTAG
codigo_x87 = bytes.fromhex("dd03dc7308dc4b08dc6b10dd5b18dd4318dc5b20dfe0")
uc.mem_write(0x401390, codigo_x87)
esperado = []
for samples in ((6., 2., 10., 4.), (3., 2., 0., 0.), (8., 4., 9., 0.)):
    uc.reg_write(UC_X86_REG_FPCW, 0x037f)
    uc.reg_write(UC_X86_REG_FPSW, 0)
    uc.reg_write(UC_X86_REG_FPTAG, 0xffff)
    uc.reg_write(UC_X86_REG_EAX, 0xabcdef00)
    uc.reg_write(UC_X86_REG_EBX, 96)
    uc.reg_write(UC_X86_REG_ESP, 32)
    uc.mem_write(96, struct.pack("<5d", *samples[:3], 0., samples[3]))
    uc.emu_start(0x401390, 0x401390 + len(codigo_x87))
    esperado.append([uc.reg_read(UC_X86_REG_EAX), int.from_bytes(uc.mem_read(120, 8), "little"), 0, 36])
obtido = [list(map(int, line.split())) for line in subprocess.check_output(
    [sys.argv[1], "--x87"], text=True).splitlines()]
if obtido != esperado:
    raise SystemExit(f"x87 divergiu: esperado={esperado}; obtido={obtido}")
print("FLD, FSTP, aritmética em memória, FCOMP e FNSTSW conferidos contra Unicorn")
