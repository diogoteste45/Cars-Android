// Teste de host do HLE D3D9 contra um MOCK do d3d9.h, usando o X86Dispatch/x86_icall/dfd_load32 REAIS do gerador.
// Reproduz, no host, exatamente o protocolo que o código gerado usa em CALL indireto (push args, push retorno, x86_icall, checa eip_atual).
#include "hle.hpp"
#include <d3d9.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
using namespace dfd::hle;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c); std::exit(1); } } while (0)

struct MockSurface : IDirect3DSurface9 {
    ULONG ref = 1; std::vector<uint32_t> px; UINT w = 8, h = 8;
    HRESULT QueryInterface(const void*, void**) override { return -1; }
    ULONG AddRef() override { return ++ref; }
    ULONG Release() override { ULONG r = --ref; if (!r) delete this; return r; }
    HRESULT GetDesc(D3DSURFACE_DESC* d) override { d->Format = D3DFMT_X8R8G8B8; d->Width = w; d->Height = h; return 0; }
    HRESULT LockRect(D3DLOCKED_RECT* l, const RECT*, DWORD) override { l->Pitch = int(w * 4); l->pBits = px.data(); return 0; }
    HRESULT UnlockRect() override { return 0; }
};
static int live_objects = 0;
template<class Interface>
struct MockBuffer : Interface {
    ULONG refs = 1;
    std::vector<std::uint8_t> bytes;
    unsigned locks = 0, unlocks = 0;
    DWORD flags = 0;

    explicit MockBuffer(UINT size) : bytes(size, 0xCD) { ++live_objects; }
    ~MockBuffer() { --live_objects; }
    HRESULT QueryInterface(const void*, void**) override { return -1; }
    ULONG AddRef() override { return ++refs; }
    ULONG Release() override { const ULONG result = --refs; if (!result) delete this; return result; }
    HRESULT Lock(UINT offset, UINT size, void** out, DWORD flag) override {
        CHECK(size && offset + size <= bytes.size());
        ++locks;
        flags = flag;
        *out = bytes.data() + offset;
        return D3D_OK;
    }
    HRESULT Unlock() override { ++unlocks; return D3D_OK; }
};

using MockVertexBuffer = MockBuffer<IDirect3DVertexBuffer9>;
using MockIndexBuffer = MockBuffer<IDirect3DIndexBuffer9>;

struct MockDevice : IDirect3DDevice9Ex {
    DWORD ex_flags = 0;
    HRESULT PresentEx(const RECT* src, const RECT* dst, HWND wnd, const void* dirty, DWORD flags) override {
        ex_flags = flags;
        return Present(src, dst, wnd, dirty);
    }
    MockIndexBuffer* index = nullptr;
    unsigned indexed_draws = 0;
    HRESULT CreateIndexBuffer(UINT size, DWORD, D3DFORMAT format, D3DPOOL,
                              IDirect3DIndexBuffer9** out, void*) override {
        CHECK(format == D3DFMT_INDEX16);
        *out = new MockIndexBuffer(size);
        return D3D_OK;
    }
    HRESULT SetIndices(IDirect3DIndexBuffer9* buffer) override {
        index = static_cast<MockIndexBuffer*>(buffer);
        return D3D_OK;
    }
    HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE type, int base, UINT min, UINT num,
                                 UINT first, UINT count) override {
        CHECK(type == D3DPT_TRIANGLELIST && base == 4 && min == 0 && num == 4 && first == 10 && count == 2);
        CHECK(index && index->bytes[20] == 1);
        ++indexed_draws;
        return D3D_OK;
    }
    MockVertexBuffer* vb = nullptr;
    unsigned buffered_draws = 0;
    HRESULT CreateVertexBuffer(UINT size, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9** out, void*) override {
        vb = new MockVertexBuffer(size);
        *out = vb;
        return D3D_OK;
    }
    HRESULT SetStreamSource(UINT stream, IDirect3DVertexBuffer9* buffer, UINT offset, UINT stride) override {
        CHECK(stream == 0 && buffer == vb && offset == 4 && stride == 20);
        return D3D_OK;
    }
    HRESULT DrawPrimitive(D3DPRIMITIVETYPE type, UINT first, UINT count) override {
        CHECK(type == D3DPT_TRIANGLELIST && first == 2 && count == 2);
        ++buffered_draws;
        return D3D_OK;
    }
    HRESULT SetRenderState(D3DRENDERSTATETYPE state, DWORD value) override {
        CHECK(state == 7 && value == 0);
        return D3D_OK;
    }
    ULONG ref = 1; uint32_t back = 0; unsigned clears = 0, presents = 0; D3DCOLOR last = 0; DWORD last_flags = 0; HWND present_wnd = nullptr;
    MockDevice() { ++live_objects; } ~MockDevice() { --live_objects; }
    HRESULT QueryInterface(const void*, void**) override { return -1; }
    ULONG AddRef() override { return ++ref; }
    ULONG Release() override { ULONG r = --ref; if (!r) delete this; return r; }
#define S(n) HRESULT p##n() override { return -1; }
    S(3) S(4) S(5) S(6) S(7) S(8) S(9) S(10) S(11) S(12) S(13) S(14) S(15) S(16) S(19) S(20) S(21) S(22) S(23) S(24) S(25) S(28) S(29) S(30) S(31) S(33) S(34) S(35) S(37) S(38) S(39) S(40)
    S(44) S(45) S(46) S(47) S(48) S(49) S(50) S(51) S(52) S(53) S(54) S(55) S(56) S(58) S(59) S(60) S(61) S(62) S(63) S(64) S(65) S(66) S(67) S(68) S(69) S(70) S(71) S(72) S(73) S(74) S(75) S(76) S(77) S(78) S(79) S(80)
    S(84) S(85) S(86) S(87) S(88)
    HRESULT DrawPrimitiveUP(unsigned, UINT, const void*, UINT) override { return -1; }
    HRESULT SetFVF(DWORD) override { return -1; }
    HRESULT Present(const RECT*, const RECT*, HWND w, const void*) override { ++presents; present_wnd = w; return 0; }
    HRESULT GetBackBuffer(UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9** o) override { auto* s = new MockSurface; s->px.assign(64, back); *o = s; return 0; }
    HRESULT GetRenderTargetData(IDirect3DSurface9* a, IDirect3DSurface9* b) override { static_cast<MockSurface*>(b)->px = static_cast<MockSurface*>(a)->px; return 0; }
    HRESULT CreateOffscreenPlainSurface(UINT w, UINT h, D3DFORMAT, D3DPOOL, IDirect3DSurface9** o, void*) override { auto* s = new MockSurface; s->w = w; s->h = h; s->px.assign(w * h, 0); *o = s; return 0; }
    HRESULT BeginScene() override { return 0; } HRESULT EndScene() override { return 0; }
    HRESULT Clear(DWORD, const D3DRECT*, DWORD f, D3DCOLOR c, float, DWORD) override { ++clears; last = c; last_flags = f; if (f & D3DCLEAR_TARGET) back = c; return 0; }
};
#undef S
#define S(n) HRESULT p##n() override { return -1; }
struct MockD3D9 : IDirect3D9Ex {
    HRESULT CreateDeviceEx(UINT a, D3DDEVTYPE t, HWND f, DWORD fl, D3DPRESENT_PARAMETERS* p,
                           D3DDISPLAYMODEEX* mode, IDirect3DDevice9Ex** out) override {
        CHECK(mode == nullptr);
        IDirect3DDevice9* legacy = nullptr;
        const auto hr = CreateDevice(a, t, f, fl, p, &legacy);
        *out = static_cast<IDirect3DDevice9Ex*>(legacy);
        return hr;
    }
    ULONG ref = 1; D3DPRESENT_PARAMETERS pp{}; HWND focus = nullptr; DWORD flags = 0; UINT adapter = 9; D3DDEVTYPE type{}; MockDevice* dev = nullptr; D3DPRESENT_PARAMETERS pp_after{};
    MockD3D9() { ++live_objects; } ~MockD3D9() { --live_objects; }
    HRESULT QueryInterface(const void*, void**) override { return -1; }
    ULONG AddRef() override { return ++ref; }
    ULONG Release() override { ULONG r = --ref; if (!r) delete this; return r; }
    S(3) S(4) S(5) S(6) S(7) S(8) S(9) S(10) S(11) S(12) S(13) S(14) S(15)
    HRESULT CreateDevice(UINT a, D3DDEVTYPE t, HWND f, DWORD fl, D3DPRESENT_PARAMETERS* p, IDirect3DDevice9** o) override {
        adapter = a; type = t; focus = f; flags = fl; pp = *p; dev = new MockDevice; *o = dev;
        p->BackBufferWidth = 640; p->BackBufferHeight = 480; pp_after = *p; return 0;
    }
};
struct FakeWindow : WindowBackend {
    int created = 0, pumped = 0; int dummy = 0;
    void* create(const char* t, int, int, int w, int h) override { ++created; title = t; ww = w; wh = h; return &dummy; }
    void pump() override { ++pumped; } void destroy(void*) override {}
    std::string title; int ww = 0, wh = 0;
};

static u32 call_stdcall(X86Context& c, std::uint8_t* b, u32 target, std::initializer_list<u32> args, u32 ret_addr) {
    const u32 esp0 = c.esp, ebx = c.ebx, esi = c.esi, edi = c.edi, ebp = c.ebp;
    std::vector<u32> v(args); for (auto it = v.rbegin(); it != v.rend(); ++it) { c.esp -= 4; dfd_store32(b, c.esp, *it); }
    c.esp -= 4; dfd_store32(b, c.esp, ret_addr);
    c.eip_atual = 0x40100A;                                  // o gerador grava o IP da instrução CALL antes de x86_icall
    x86_icall(c, b, target);
    CHECK(c.eip_atual == ret_addr);                          // = o `if(ctx.eip_atual != ret) x86_trap` do gerador
    CHECK(c.esp == esp0);                                    // stdcall: o callee desempilhou retorno + argumentos
    CHECK(c.ebx == ebx && c.esi == esi && c.edi == edi && c.ebp == ebp);   // registradores callee-saved intactos
    return c.eax;
}

int main() {
    GuestSpace gs; Runtime rt; rt.base = gs.base; rt.text_begin = 0x401000; rt.text_end = 0x4011C0;   // call-site 0x40100A dentro da faixa
    gs.map_rw(0x00200000, 0x100000); gs.map_rw(rt.heap, rt.heap_end - rt.heap); gs.map_rw(0x00401000, 0x3000);
    auto table = std::make_unique<X86Dispatch>(); rt.table = table.get();
    FakeWindow win; rt.window = &win; rt.verify = true; rt.expect_mul = 2;
    MockD3D9* mock = nullptr;
    rt.create_d3d9 = [&](unsigned sdk) -> void* { CHECK(sdk == 32); mock = new MockD3D9; return mock; };
    ImportTable imp; init_win32(imp); init_d3d9(rt, imp);
    X86Context c; c.dispatch = table.get(); c.esp = 0x002FFFF0; c.ebx = 0xB0B0B0B0; c.esi = 0x51515151; c.edi = 0xD1D1D1D1; c.ebp = 0xEBEBEBEB;
    std::uint8_t* b = gs.base;
    const u32 T_CWE = alloc_thunk(rt, imp["user32.dll!createwindowexa"]), T_D3D = alloc_thunk(rt, imp["d3d9.dll!direct3dcreate9"]);
    const u32 RET = 0x401050;
    std::memcpy(b + 0x402100, "STATIC", 7); std::memcpy(b + 0x402110, "DFD PoC D3D9", 13);   // strings no "rdata" do convidado

    const u32 hwnd = call_stdcall(c, b, T_CWE, {0, 0x402100, 0x402110, 0x10CF0000, 100, 100, 640, 480, 0, 0, 0, 0}, RET);
    CHECK(hwnd != 0 && hwnd < 0x100000 && win.created == 1 && win.title == "DFD PoC D3D9" && win.ww == 640);   // handle convidado, nunca ponteiro do host
    const u32 d3d = call_stdcall(c, b, T_D3D, {32}, RET);
    CHECK(d3d >= rt.heap - 0x100000 && mock && mock->ref == 1);
    const u32 vt = dfd_load32(b, d3d);
    // D3DPRESENT_PARAMETERS de 32 bits no convidado (56 bytes), igual ao montado pelo PE de teste
    const u32 pp = 0x002FF000, outp = 0x002FF100;
    const u32 f[14] = {640, 480, 22, 1, 0, 0, 1, hwnd, 1, 0, 0, 0, 0, 0}; for (int i = 0; i < 14; ++i) dfd_store32(b, pp + 4 * i, f[i]);
    CHECK(call_stdcall(c, b, dfd_load32(b, vt + 0x40), {d3d, 0, 1, hwnd, 0x20, pp, outp}, RET) == 0);   // CreateDevice
    CHECK(mock->adapter == 0 && mock->type == D3DDEVTYPE_HAL && mock->flags == 0x20 && mock->focus == &win.dummy);
    CHECK(mock->pp.BackBufferWidth == 640 && mock->pp.BackBufferHeight == 480 && mock->pp.BackBufferFormat == D3DFMT_X8R8G8B8);
    CHECK(mock->pp.BackBufferCount == 1 && mock->pp.SwapEffect == D3DSWAPEFFECT_DISCARD && mock->pp.Windowed == 1 && mock->pp.hDeviceWindow == &win.dummy);
    CHECK(sizeof(D3DPRESENT_PARAMETERS) == 64 && sizeof(u32) * 14 == 56);                              // host x64 != guest x86: por isso a conversão é campo a campo
    const u32 dev = dfd_load32(b, outp); CHECK(dev != 0 && dfd_load32(b, pp + 28) == hwnd);           // hDeviceWindow permanece o handle convidado
    const u32 dvt = dfd_load32(b, dev); CHECK(dvt == rt.vtbl_dev && vt == rt.vtbl_d3d9);
    for (unsigned i = 0; i < 120; ++i) {                                                                // mesmo laço do PE de teste
        const u32 color = 0xFF000000u | ((i * 2) << 16) | (255u - i * 2);
        CHECK(call_stdcall(c, b, dfd_load32(b, dvt + 0xAC), {dev, 0, 0, 1, color, 0x3F800000, 0}, RET) == 0);
        CHECK(mock->dev->last == color && mock->dev->last_flags == 1);
        CHECK(call_stdcall(c, b, dfd_load32(b, dvt + 0x44), {dev, 0, 0, 0, 0}, RET) == 0);
    }
    CHECK(mock->dev->clears == 120 && mock->dev->presents == 120 && rt.presents == 120 && rt.verified == 120 && win.pumped == 120);
    auto invoke = [&](u32 self, unsigned slot, std::initializer_list<u32> args) {
        return call_stdcall(c, b, dfd_load32(b, dfd_load32(b, self) + 4 * slot), args, RET);
    };
    CHECK(invoke(dev, 26, {dev, 128, D3DUSAGE_DYNAMIC, 0x44, D3DPOOL_DEFAULT, outp, 0}) == D3D_OK);
    const u32 vb = dfd_load32(b, outp);
    const u32 rejected = static_cast<u32>(D3DERR_INVALIDCALL);
    CHECK(invoke(vb, 11, {vb, 120, 12, outp, 0}) == rejected);
    CHECK(invoke(vb, 11, {vb, 4, 8, outp, D3DLOCK_DISCARD | D3DLOCK_NOOVERWRITE}) == rejected);
    CHECK(invoke(vb, 11, {vb, 4, 8, outp, D3DLOCK_DISCARD}) == D3D_OK);
    const u32 shadow = dfd_load32(b, outp);
    CHECK(shadow >= 0x10000000 && shadow < rt.heap_end);
    CHECK(dfd_load32(b, shadow) == 0 && dfd_load32(b, shadow + 4) == 0 && mock->dev->vb->locks == 0);
    CHECK(invoke(vb, 11, {vb, 4, 8, outp, 0}) == rejected);
    dfd_store32(b, shadow, 0x12345678);
    CHECK(invoke(vb, 12, {vb}) == D3D_OK);
    CHECK(mock->dev->vb->bytes[4] == 0x78 && mock->dev->vb->bytes[3] == 0xCD);
    CHECK(mock->dev->vb->flags == D3DLOCK_DISCARD && mock->dev->vb->unlocks == 1);
    CHECK(invoke(vb, 12, {vb}) == rejected);
    CHECK(invoke(vb, 11, {vb, 8, 0, outp, D3DLOCK_NOOVERWRITE}) == D3D_OK);
    CHECK(invoke(vb, 12, {vb}) == D3D_OK && mock->dev->vb->flags == D3DLOCK_NOOVERWRITE);
    CHECK(invoke(dev, 100, {dev, 0, vb, 4, 20}) == D3D_OK);
    CHECK(invoke(dev, 57, {dev, 7, 0}) == D3D_OK);
    CHECK(invoke(dev, 81, {dev, D3DPT_TRIANGLELIST, 2, 2}) == D3D_OK && mock->dev->buffered_draws == 1);
    CHECK(invoke(vb, 2, {vb}) == 0 && dfd_load32(b, vb) == 0);
    CHECK(invoke(dev, 27, {dev, 128, 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, outp, 0}) == D3D_OK);
    const u32 ib = dfd_load32(b, outp);
    CHECK(invoke(ib, 11, {ib, 20, 12, outp, 0}) == D3D_OK);
    const u32 index_shadow = dfd_load32(b, outp);
    CHECK(index_shadow >= 0x10000000 && index_shadow < rt.heap_end && !dfd_load32(b, index_shadow));
    dfd_store32(b, index_shadow, 1);
    CHECK(invoke(ib, 12, {ib}) == D3D_OK);
    CHECK(invoke(dev, 104, {dev, ib}) == D3D_OK);
    CHECK(invoke(dev, 82, {dev, D3DPT_TRIANGLELIST, 4, 0, 4, 60, 2}) == rejected);
    CHECK(invoke(dev, 82, {dev, D3DPT_TRIANGLELIST, 4, 0, 4, 10, 0xFFFFFFFFu}) == rejected);
    CHECK(invoke(dev, 82, {dev, D3DPT_TRIANGLELIST, 4, 0, 4, 10, 2}) == D3D_OK);
    CHECK(mock->dev->indexed_draws == 1);
    CHECK(invoke(dev, 104, {dev, 0}) == D3D_OK);
    CHECK(invoke(ib, 2, {ib}) == 0);
    // slot sem implementação -> trap explícito
    try { call_stdcall(c, b, dfd_load32(b, dvt + 44 * 4), {dev}, RET); CHECK(false); } catch (const std::runtime_error& e) { CHECK(std::string(e.what()).find("slot 44") != std::string::npos); }
    c.esp = 0x002FFFF0;
    // this de outra interface -> erro, não UB
    try { call_stdcall(c, b, dfd_load32(b, dvt + 0xAC), {d3d, 0, 0, 1, 0, 0, 0}, RET); CHECK(false); } catch (const std::runtime_error&) {}
    c.esp = 0x002FFFF0;
    // chamada vinda de fora do .text recompilado -> erro de proveniência
    { c.eip_atual = 0; std::vector<u32> a{dev}; c.esp -= 8; dfd_store32(b, c.esp + 4, dev); dfd_store32(b, c.esp, RET);
      try { c.eip_atual = 0x500000; x86_icall(c, b, dfd_load32(b, dvt + 0x08)); CHECK(false); } catch (const std::runtime_error& e) { CHECK(std::string(e.what()).find("fora do .text") != std::string::npos); } c.esp = 0x002FFFF0; }
    CHECK(call_stdcall(c, b, dfd_load32(b, dvt + 8), {dev}, RET) == 0);        // Release do dispositivo -> 0
    CHECK(dfd_load32(b, dev) == 0);                                            // vtbl zerada após o último Release
    CHECK(call_stdcall(c, b, dfd_load32(b, vt + 8), {d3d}, RET) == 0);
    CHECK(live_objects == 0 && rt.com.empty());

    rt.verify = false;
    rt.create_d3d9_ex = [&](unsigned sdk, void*& out) {
        CHECK(sdk == D3D_SDK_VERSION);
        mock = new MockD3D9;
        out = static_cast<IDirect3D9Ex*>(mock);
        return D3D_OK;
    };
    const u32 create_ex = alloc_thunk(rt, imp.at("d3d9.dll!direct3dcreate9ex"));
    CHECK(call_stdcall(c, b, create_ex, {32, 0}, RET) == rejected);
    CHECK(call_stdcall(c, b, create_ex, {32, outp}, RET) == D3D_OK);
    const u32 ex = dfd_load32(b, outp);
    CHECK(rt.com.at(ex).extended);
    CHECK(invoke(ex, 20, {ex, 0, 1, hwnd, 0x20, pp, 0, outp}) == D3D_OK);
    const u32 device_ex = dfd_load32(b, outp);
    CHECK(rt.com.at(device_ex).extended && dfd_load32(b, pp + 28) == hwnd);
    CHECK(invoke(device_ex, 121, {device_ex, 0, 0, hwnd, 0, 0x2}) == D3D_OK);
    CHECK(mock->dev->ex_flags == 0x2 && mock->dev->present_wnd == &win.dummy);
    CHECK(invoke(device_ex, 2, {device_ex}) == 0);
    CHECK(invoke(ex, 2, {ex}) == 0);
    CHECK(live_objects == 0 && rt.com.empty());
    std::puts("OK: Direct3DCreate9Ex, CreateDeviceEx e PresentEx via x86_icall");
    std::puts("OK: HLE D3D9 (mock) — 120 frames, convenção stdcall, conversão de PP, handles, traps");
}
