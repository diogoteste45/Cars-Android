#!/usr/bin/env python3
"""Gera um PE32 mínimo (sem CRT) que usa só instruções do subconjunto do CarsRecomp (fase 2).
Uso: make_pe.py saida.exe [--mul N] [--frames N]
Frame i pinta 0xFF000000 | ((i*MUL)&255)<<16 | (255-(i*MUL)&255): a cor sai de aritmética do convidado."""
import struct, sys, argparse

IMG = 0x400000
EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI = range(8)

class Asm:
    def __init__(s): s.b = bytearray(); s.labels = {}; s.fix = []
    def u32(s, v): s.b += struct.pack('<I', v & 0xFFFFFFFF)
    def mem(s, reg, base, d):
        assert base != ESP
        if d == 0 and base != EBP: s.b.append((0 << 6) | (reg << 3) | base)
        elif -128 <= d <= 127: s.b.append((1 << 6) | (reg << 3) | base); s.b += struct.pack('<b', d)
        else: s.b.append((2 << 6) | (reg << 3) | base); s.u32(d)
    def rr(s, op, dst, src): s.b += bytes([op, 0xC0 | (src << 3) | dst])   # op /r  (dst = r/m, src = reg)
    def push_i(s, v): s.b.append(0x68); s.u32(v)
    def push_r(s, r): s.b.append(0x50 + r)
    def pop_r(s, r): s.b.append(0x58 + r)
    def mov_ri(s, r, v): s.b.append(0xB8 + r); s.u32(v)
    def mov_rr(s, d, r): s.rr(0x89, d, r)
    def mov_rm(s, r, base, d): s.b.append(0x8B); s.mem(r, base, d)
    def mov_mr(s, base, d, r): s.b.append(0x89); s.mem(r, base, d)
    def mov_mi(s, base, d, v): s.b.append(0xC7); s.mem(0, base, d); s.u32(v)
    def lea(s, r, base, d): s.b.append(0x8D); s.mem(r, base, d)
    def call_abs(s, va): s.b += b'\xFF\x15'; s.u32(va)
    def call_m(s, base, d): s.b.append(0xFF); s.mem(2, base, d)
    def test_rr(s, a, b): s.rr(0x85, a, b)
    def add_rr(s, d, r): s.rr(0x01, d, r)
    def sub_rr(s, d, r): s.rr(0x29, d, r)
    def or_rr(s, d, r): s.rr(0x09, d, r)
    def xor_rr(s, d, r): s.rr(0x31, d, r)
    def cmp_ri(s, r, v): s.b += bytes([0x81, 0xF8 | r]); s.u32(v)
    def or_ri(s, r, v): s.b += bytes([0x81, 0xC8 | r]); s.u32(v)
    def sub_ri(s, r, v): s.b += bytes([0x81, 0xE8 | r]); s.u32(v)
    def shl_ri(s, r, n): s.b += bytes([0xC1, 0xE0 | r, n])
    def inc(s, r): s.b.append(0x40 + r)
    def ret(s): s.b.append(0xC3)
    def label(s, n): s.labels[n] = len(s.b)
    def jcc(s, cc, n): s.b += bytes([0x0F, cc]); s.fix.append((len(s.b), n)); s.u32(0)
    def jz(s, n): s.jcc(0x84, n)
    def js(s, n): s.jcc(0x88, n)
    def jb(s, n): s.jcc(0x82, n)
    def done(s):
        for pos, n in s.fix: s.b[pos:pos+4] = struct.pack('<i', s.labels[n] - (pos + 4))
        return bytes(s.b)

def build(mul, frames, triangle=False):
    # ---- .rdata (RVA 0x2000): descritores, ILT/IAT, nomes, strings
    imports = [('KERNEL32.dll', ['ExitProcess', 'Sleep']), ('USER32.dll', ['CreateWindowExA']), ('d3d9.dll', ['Direct3DCreate9'])]
    R = 0x2000; r = bytearray()
    off = (len(imports) + 1) * 20
    ilt, iat, strs = {}, {}, bytearray()
    for dll, fns in imports:
        ilt[dll] = off; off += 4 * (len(fns) + 1)
        iat[dll] = off; off += 4 * (len(fns) + 1)
    names_base = off; hint = {}; dllname = {}
    for dll, fns in imports:
        dllname[dll] = names_base + len(strs); strs += dll.encode() + b'\0'
        for f in fns:
            if len(strs) & 1: strs += b'\0'
            hint[f] = names_base + len(strs); strs += b'\0\0' + f.encode() + b'\0'
    str_cls = names_base + len(strs); strs += b'STATIC\0'
    str_title = names_base + len(strs); strs += b'CARS PoC D3D9\0'
    rd = bytearray(names_base + len(strs))
    for i, (dll, fns) in enumerate(imports):
        struct.pack_into('<IIIII', rd, i * 20, R + ilt[dll], 0, 0, R + dllname[dll], R + iat[dll])
        for j, f in enumerate(fns):
            struct.pack_into('<I', rd, ilt[dll] + 4 * j, R + hint[f]); struct.pack_into('<I', rd, iat[dll] + 4 * j, R + hint[f])
    rd[names_base:] = strs
    if triangle:
        # Vértices pré-transformados: x, y, z, rhw e ARGB.
        rd += bytes(-len(rd) % 4)
        vertices = IMG + R + len(rd)
        for x, y in ((64, 64), (320, 64), (64, 320)):
            rd += struct.pack('<4fI', x, y, 0.5, 1, 0xFF00FF00)
    IAT = {f: IMG + R + iat[dll] + 4 * j for dll, fns in imports for j, f in enumerate(fns)}
    # ---- .text (RVA 0x1000)
    a = Asm()
    a.push_r(EBP); a.mov_rr(EBP, ESP); a.push_r(EBX); a.sub_ri(ESP, 0x50)
    for v in (0, 0, 0, 0, 480, 640, 100, 100, 0x10CF0000, IMG + R + str_title, IMG + R + str_cls, 0): a.push_i(v)
    a.call_abs(IAT['CreateWindowExA']); a.mov_mr(EBP, -0xC, EAX); a.test_rr(EAX, EAX); a.jz('fail')
    a.push_i(32); a.call_abs(IAT['Direct3DCreate9']); a.mov_mr(EBP, -4, EAX); a.test_rr(EAX, EAX); a.jz('fail')
    pp = [(0x48, 640), (0x44, 480), (0x40, 22), (0x3C, 1), (0x38, 0), (0x34, 0), (0x30, 1)]
    for o, v in pp: a.mov_mi(EBP, -o, v)
    a.mov_rm(EAX, EBP, -0xC); a.mov_mr(EBP, -0x2C, EAX)
    for o, v in [(0x28, 1), (0x24, 0), (0x20, 0), (0x1C, 0), (0x18, 0), (0x14, 0)]: a.mov_mi(EBP, -o, v)
    a.lea(EAX, EBP, -8); a.push_r(EAX); a.lea(EAX, EBP, -0x48); a.push_r(EAX)
    a.push_i(0x20); a.mov_rm(EAX, EBP, -0xC); a.push_r(EAX); a.push_i(1); a.push_i(0)
    a.mov_rm(EAX, EBP, -4); a.push_r(EAX); a.mov_rm(EAX, EAX, 0); a.call_m(EAX, 0x40)   # IDirect3D9::CreateDevice (slot 16)
    a.test_rr(EAX, EAX); a.js('fail'); a.xor_rr(EBX, EBX)
    a.label('loop')
    a.mov_rr(EAX, EBX)
    for _ in range(mul - 1): a.add_rr(EAX, EBX)                       # eax = i*mul
    a.mov_ri(EDX, 255); a.sub_rr(EDX, EAX)        # 255-eax: válido enquanto i*mul <= 255
    a.shl_ri(EAX, 16); a.or_rr(EAX, EDX); a.or_ri(EAX, 0xFF000000)
    for v in (0, 0x3F800000): a.push_i(v)
    a.push_r(EAX); a.push_i(1); a.push_i(0); a.push_i(0)
    a.mov_rm(EAX, EBP, -8); a.push_r(EAX); a.mov_rm(EAX, EAX, 0); a.call_m(EAX, 0xAC)  # IDirect3DDevice9::Clear (slot 43)
    a.test_rr(EAX, EAX); a.js('fail')
    if triangle:
        def device_call(slot, *args):
            for arg in reversed(args):
                a.push_i(arg)
            a.mov_rm(EAX, EBP, -8)
            a.push_r(EAX)
            a.mov_rm(EAX, EAX, 0)
            a.call_m(EAX, slot * 4)
            a.test_rr(EAX, EAX)
            a.js('fail')

        device_call(41)  # BeginScene
        device_call(89, 0x44)  # SetFVF: XYZRHW | DIFFUSE
        device_call(83, 4, 1, vertices, 20)  # DrawPrimitiveUP: TRIANGLELIST
        device_call(42)  # EndScene
    for _ in range(4): a.push_i(0)
    a.mov_rm(EAX, EBP, -8); a.push_r(EAX); a.mov_rm(EAX, EAX, 0); a.call_m(EAX, 0x44)  # IDirect3DDevice9::Present (slot 17)
    a.test_rr(EAX, EAX); a.js('fail')
    a.push_i(16); a.call_abs(IAT['Sleep'])
    a.inc(EBX); a.cmp_ri(EBX, frames); a.jb('loop')
    for slot_obj in (-8, -4):
        a.mov_rm(EAX, EBP, slot_obj); a.push_r(EAX); a.mov_rm(EAX, EAX, 0); a.call_m(EAX, 8)   # Release (slot 2)
    a.push_i(0); a.call_abs(IAT['ExitProcess']); a.ret()
    a.label('fail'); a.push_i(1); a.call_abs(IAT['ExitProcess']); a.ret()
    code = a.done()
    # ---- arquivo PE
    def al(n, x): return (n + x - 1) // x * x
    tsz, rsz = al(len(code), 0x200), al(len(rd), 0x200)
    hdr = bytearray(0x200)
    hdr[0:2] = b'MZ'; struct.pack_into('<I', hdr, 0x3C, 0x80); struct.pack_into('<I', hdr, 0x80, 0x4550)
    struct.pack_into('<HHIIIHH', hdr, 0x84, 0x14C, 2, 0, 0, 0, 224, 0x0103)
    o = 0x98
    struct.pack_into('<HBBIIIIII', hdr, o, 0x10B, 14, 0, tsz, rsz, 0, 0x1000, 0x1000, 0x2000)
    struct.pack_into('<IIIHHHHHHIIIIHHIIIIII', hdr, o + 28, IMG, 0x1000, 0x200, 4, 0, 0, 0, 4, 0, 0, 0x3000, 0x200, 0, 2, 0, 0x100000, 0x1000, 0x100000, 0x1000, 0, 16)
    struct.pack_into('<II', hdr, o + 96 + 8, R, (len(imports) + 1) * 20)     # diretório de imports
    sec = o + 224
    for i, (n, vs, rva, rs, ro, fl) in enumerate([(b'.text', len(code), 0x1000, tsz, 0x200, 0x60000020), (b'.rdata', len(rd), 0x2000, rsz, 0x200 + tsz, 0x40000040)]):
        struct.pack_into('<8sIIIIIIHHI', hdr, sec + 40 * i, n, vs, rva, rs, ro, 0, 0, 0, 0, fl)
    return bytes(hdr) + code.ljust(tsz, b'\xCC') + bytes(rd).ljust(rsz, b'\0'), code, IAT

if __name__ == '__main__':
    p = argparse.ArgumentParser(); p.add_argument('out'); p.add_argument('--mul', type=int, default=2); p.add_argument('--frames', type=int, default=120)
    p.add_argument("--triangle", action="store_true")
    ar = p.parse_args()
    if ar.mul < 1 or ar.frames < 1 or ar.mul * (ar.frames - 1) > 255:
        p.error("mul e frames precisam manter o gradiente entre 0 e 255")
    exe, code, iat = build(ar.mul, ar.frames, ar.triangle)
    open(ar.out, 'wb').write(exe); open(ar.out + '.text.bin', 'wb').write(code)
    print(f'{ar.out}: {len(exe)} bytes, .text {len(code)} bytes, entry 0x401000, IAT {dict((k, hex(v)) for k, v in iat.items())}')
