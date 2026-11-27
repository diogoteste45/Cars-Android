#!/usr/bin/env python3
"""Interpreta o .text do PE lendo a saída do objdump (decodificador independente do montador)
e registra a sequência de chamadas de API. Verifica a lógica do PE de teste, não o recompilador."""
import re, struct, subprocess, sys
exe = sys.argv[1]; d = open(exe, 'rb').read()
code = open(exe + '.text.bin', 'rb').read()
out = subprocess.check_output(['objdump', '-D', '-b', 'binary', '-m', 'i386', '-M', 'intel', '--adjust-vma=0x401000', exe + '.text.bin'], text=True)
ins = {}
for l in out.splitlines():
    m = re.match(r'\s*([0-9a-f]+):\t([0-9a-f ]+?)\s*\t(\S+)\s*(.*)$', l)
    if m: ins[int(m[1], 16)] = (len(m[2].split()), m[3], m[4].strip())
R = {n: 0 for n in 'eax ecx edx ebx esp ebp esi edi'.split()}; M = {}; F = dict(zf=0, sf=0, cf=0)
R['esp'] = 0x300000
def rd(a): return struct.unpack('<I', bytes(M.get(a + i, 0) for i in range(4)))[0]
def wr(a, v):
    for i, b in enumerate(struct.pack('<I', v & 0xFFFFFFFF)): M[a + i] = b
# PE em memória (rdata para ler strings/IAT)
rdata_off = 0x200 + ((len(code) + 0x1FF) // 0x200) * 0x200
for i, b in enumerate(d[rdata_off:rdata_off + 0x200]): M[0x402000 + i] = b
def cstr(a):
    s = b''
    while M.get(a, 0): s += bytes([M[a]]); a += 1
    return s.decode()
IATN = {}
# IAT -> nome (lido dos descritores de import do próprio arquivo)
o = 0x402000
while rd(o + 12):
    dll = cstr(0x400000 + rd(o + 12)); t = rd(o + 16)
    while rd(0x400000 + t):
        IATN[0x400000 + t] = dll + '!' + cstr(0x400000 + rd(0x400000 + t) + 2); t += 4
    o += 20
def val(s):
    s = s.strip()
    if s in R: return R[s]
    m = re.fullmatch(r'(?:DWORD PTR )?\[(\w+)(?:([+-])(0x[0-9a-f]+))?\]', s)
    if m: return rd(addr(s))
    m = re.fullmatch(r'DWORD PTR ds:(0x[0-9a-f]+)', s)
    if m: return rd(int(m[1], 16))
    return int(s, 16)
def addr(s):
    m = re.fullmatch(r'(?:DWORD PTR )?\[(\w+)(?:([+-])(0x[0-9a-f]+))?\]', s.strip())
    a = R[m[1]]
    if m[2]: a += int(m[3], 16) * (1 if m[2] == '+' else -1)
    return a & 0xFFFFFFFF
def setf(r, cf=None):
    r &= 0xFFFFFFFF; F['zf'] = int(r == 0); F['sf'] = r >> 31
    if cf is not None: F['cf'] = cf
    return r
log = []; heap = [0x10000000]; objs = {}; VT = {'d3d9': 0x7F000000, 'dev': 0x7F001000}
def thunk(kind, slot): return VT[kind] + slot * 4 // 4 * 16
def new(kind):
    a = heap[0]; heap[0] += 16; wr(a, VT[kind]); objs[a] = kind
    for s in range(0, 120): wr(VT[kind] + s * 4, 0x7F100000 + (0 if kind == 'd3d9' else 0x1000) + s * 16)
    return a
call_pc = None; ret_to = None
def hle(name, nargs, retv):
    args = [rd(R['esp'] + 4 + 4 * i) for i in range(nargs)]
    log.append((name, args)); R['eax'] = retv; ret = rd(R['esp']); R['esp'] += 4 + 4 * nargs; return ret
pc = 0x401000; frames = 0; steps = 0
while True:
    steps += 1; assert steps < 200000
    n, mn, ops = ins[pc]; nxt = pc + n
    a = [x.strip() for x in re.split(r',(?![^\[]*\])', ops)] if ops else []
    if mn == 'push': R['esp'] -= 4; wr(R['esp'], val(a[0]))
    elif mn == 'pop': R[a[0]] = rd(R['esp']); R['esp'] += 4
    elif mn == 'mov':
        if a[0] in R: R[a[0]] = val(a[1])
        else: wr(addr(a[0]), val(a[1]))
    elif mn == 'lea': R[a[0]] = addr(a[1])
    elif mn == 'add': R[a[0]] = setf(R[a[0]] + val(a[1]), int(R[a[0]] + val(a[1]) > 0xFFFFFFFF))
    elif mn in ('sub', 'cmp'):
        x, y = R[a[0]], val(a[1]); r = setf(x - y, int(x < y))
        if mn == 'sub': R[a[0]] = r
    elif mn == 'or': R[a[0]] = setf(R[a[0]] | val(a[1]), 0)
    elif mn == 'xor': R[a[0]] = setf(R[a[0]] ^ val(a[1]), 0)
    elif mn == 'test': setf(R[a[0]] & val(a[1]), 0)
    elif mn == 'shl': R[a[0]] = setf(R[a[0]] << int(a[1], 16), 0)
    elif mn == 'inc': R[a[0]] = setf(R[a[0]] + 1)
    elif mn in ('je', 'js', 'jb'):
        if {'je': F['zf'], 'js': F['sf'], 'jb': F['cf']}[mn]: nxt = int(a[0], 16)
    elif mn == 'call':
        t = val(a[0]); slot = a[0]; R['esp'] -= 4; wr(R['esp'], nxt)
        if slot.startswith('DWORD PTR ds:'):
            nm = IATN[int(slot.split(':')[1], 16)]
            if nm == 'USER32.dll!CreateWindowExA': pc2 = hle(nm, 12, 0xA0001)
            elif nm == 'd3d9.dll!Direct3DCreate9': pc2 = hle(nm, 1, new('d3d9'))
            elif nm == 'KERNEL32.dll!Sleep': pc2 = hle(nm, 1, 0)
            elif nm == 'KERNEL32.dll!ExitProcess': log.append((nm, [rd(R['esp'] + 4)])); R['esp'] += 4; break
            else: raise SystemExit('import? ' + nm)
        else:
            obj = rd(R['esp'] + 4); kind = objs[obj]; s = (t - (0x7F100000 + (0 if kind == 'd3d9' else 0x1000))) // 16
            assert objs[obj] in ('d3d9', 'dev'), obj
            nm = {('d3d9', 16): ('IDirect3D9::CreateDevice', 7), ('dev', 43): ('IDirect3DDevice9::Clear', 7), ('dev', 17): ('IDirect3DDevice9::Present', 5), ('dev', 2): ('IDirect3DDevice9::Release', 1), ('d3d9', 2): ('IDirect3D9::Release', 1)}[(kind, s)]
            if nm[0].endswith('CreateDevice'):
                out_p = rd(R['esp'] + 4 + 4 * 6); wr(out_p, new('dev')); pp = rd(R['esp'] + 4 + 4 * 5)
                log.append(('PP', [rd(pp + 4 * i) for i in range(14)]))
            pc2 = hle(nm[0], nm[1], 0)
            if nm[0].endswith('Present'): frames += 1
        nxt = pc2
    elif mn == 'ret': nxt = rd(R['esp']); R['esp'] += 4
    else: raise SystemExit('mnemonic sem semântica: ' + mn)
    pc = nxt
print('passos:', steps, '| frames apresentados:', frames)
seen = [(n, a) for n, a in log]
print('chamadas:', [n for n, a in seen[:5]], '...', [n for n, a in seen[-5:]])
print('PP:', [hex(x) for x in next(a for n, a in seen if n == 'PP')])
cl = [a for n, a in seen if n == 'IDirect3DDevice9::Clear']
print('Clear #0:', [hex(x) for x in cl[0][1:]], '| Clear #119:', [hex(x) for x in cl[-1][1:]], '| total Clear:', len(cl))
bad = [i for i, a in enumerate(cl) if a[4] != (0xFF000000 | ((i * 2) << 16) | (255 - i * 2))]
print('cores divergentes da fórmula:', bad)
