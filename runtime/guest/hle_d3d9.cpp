#include "hle.hpp"
#include <d3d9.h>
#include <array>
#include <cctype>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dfd::hle {
Runtime* g_rt = nullptr;
std::string lower(std::string s) { for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
namespace {
Runtime& rt() { return *g_rt; }
std::string hx(u32 v) { char b[16]; std::snprintf(b, sizeof b, "%08X", v); return b; }

// ---- convenção x86 (stdcall): argumentos na pilha do convidado; [esp] = retorno; o callee desempilha 4 + 4*n.
u32 arg(X86Context& c, std::uint8_t* b, unsigned i) { return dfd_load32(b, c.esp + 4 + 4 * i); }
void ret(X86Context& c, std::uint8_t* b, u32 eax, unsigned nargs) {
    c.eax = eax; c.eip_atual = dfd_load32(b, c.esp); c.esp += 4 + 4 * nargs;   // espelha o RET imm16 do gerador
}
void enter(X86Context& c, const char* name) {         // c.eip_atual == endereço da instrução CALL no convidado
    auto& r = rt();
    if (r.text_end && (c.eip_atual < r.text_begin || c.eip_atual >= r.text_end))
        throw std::runtime_error(std::string("HLE ") + name + " chamado fora do .text recompilado, eip=0x" + hx(c.eip_atual));
    if (r.trace) std::fprintf(stderr, "[DFD] %-32s call-site=0x%s esp=0x%s\n", name, hx(c.eip_atual).c_str(), hx(c.esp).c_str());
}
void read_guest(std::uint8_t* b, u32 addr, void* dst, std::size_t n) {
    if (std::uint64_t{addr} + n > (std::uint64_t{1} << 32)) throw std::runtime_error("leitura fora do espaço convidado");
    std::memcpy(dst, b + addr, n);
}
void write_guest(std::uint8_t* b, u32 addr, const void* src, std::size_t n) {
    if (std::uint64_t{addr} + n > (std::uint64_t{1} << 32)) throw std::runtime_error("escrita fora do espaço convidado");
    std::memcpy(b + addr, src, n);
}
void* native_hwnd(u32 guest) {
    if (!guest) return nullptr;
    auto it = rt().hwnds.find(guest);
    if (it == rt().hwnds.end()) throw std::runtime_error("HWND convidado desconhecido: 0x" + hx(guest));
    return it->second;
}
ComObject& object(u32 guest, ComObject::Kind kind) {
    auto it = rt().com.find(guest);
    if (it == rt().com.end() || it->second.kind != kind) throw std::runtime_error("this inválido (0x" + hx(guest) + ") na chamada COM");
    return it->second;
}
u32 make_object(ComObject::Kind kind, void* real, bool extended = false) {   // 8 bytes no convidado: [vtbl][reservado]; o ponteiro real fica no host
    auto& r = rt();
    if (r.heap + 8 > r.heap_end) throw std::runtime_error("heap do convidado esgotado");
    const u32 g = r.heap; r.heap += 8;
    dfd_store32(r.base, g, kind == ComObject::D3D9 ? r.vtbl_d3d9 :
                      kind == ComObject::Device ? r.vtbl_dev :
                      kind == ComObject::VertexBuffer ? r.vtbl_vb : r.vtbl_ib);
    dfd_store32(r.base, g + 4, 0);
    r.com[g] = {kind, real};
    r.com[g].extended = extended;
    return g;
}

// ---- layout de 32 bits de D3DPRESENT_PARAMETERS (56 bytes). No host x64 o HWND tem 8 bytes (struct de 64): converter campo a campo.
struct GuestPresentParams {
    u32 BackBufferWidth, BackBufferHeight, BackBufferFormat, BackBufferCount, MultiSampleType, MultiSampleQuality,
        SwapEffect, hDeviceWindow, Windowed, EnableAutoDepthStencil, AutoDepthStencilFormat, Flags,
        FullScreen_RefreshRateInHz, PresentationInterval;
};
static_assert(sizeof(GuestPresentParams) == 56, "layout x86 de D3DPRESENT_PARAMETERS");
static_assert(sizeof(RECT) == 16 && sizeof(D3DRECT) == 16, "RECT/D3DRECT precisam de 4 x int32");

// ---- IUnknown
void com_addref(X86Context& c, std::uint8_t* b) {
    enter(c, "IUnknown::AddRef");
    auto it = rt().com.find(arg(c, b, 0));
    if (it == rt().com.end()) throw std::runtime_error("AddRef em objeto desconhecido");
    ++it->second.guest_refs;
    ret(c, b, static_cast<IUnknown*>(it->second.real)->AddRef(), 1);
}
void com_release(X86Context& c, std::uint8_t* b) {
    enter(c, "IUnknown::Release");
    const u32 g = arg(c, b, 0);
    auto it = rt().com.find(g);
    if (it == rt().com.end()) throw std::runtime_error("Release em objeto desconhecido");
    const ULONG n = static_cast<IUnknown*>(it->second.real)->Release();
    if (--it->second.guest_refs == 0) { dfd_store32(b, g, 0); rt().com.erase(it); }     // vtbl zerada: uso após Release vira trap, não UB silencioso
    ret(c, b, static_cast<u32>(n), 1);
}

// ---- Direct3DCreate9(UINT)  [stdcall, 1 arg]
void hle_Direct3DCreate9(X86Context& c, std::uint8_t* b) {
    enter(c, "d3d9!Direct3DCreate9");
    void* real = rt().create_d3d9 ? rt().create_d3d9(arg(c, b, 0)) : nullptr;
    ret(c, b, real ? make_object(ComObject::D3D9, real) : 0, 1);
}

void hle_Direct3DCreate9Ex(X86Context& c, std::uint8_t* b) {
    enter(c, "d3d9!Direct3DCreate9Ex");
    const u32 out = arg(c, b, 1);
    if (!out) { ret(c, b, static_cast<u32>(D3DERR_INVALIDCALL), 2); return; }
    dfd_store32(b, out, 0);
    if (!rt().create_d3d9_ex)
        throw std::runtime_error("Direct3DCreate9Ex indisponível neste backend");
    void* native = nullptr;
    const auto hr = rt().create_d3d9_ex(arg(c, b, 0), native);
    if (SUCCEEDED(hr) && native) {
        try {
            dfd_store32(b, out, make_object(ComObject::D3D9, native, true));
        } catch (...) {
            static_cast<IDirect3D9Ex*>(native)->Release();
            throw;
        }
    }
    ret(c, b, static_cast<u32>(hr), 2);
}

// ---- IDirect3D9::CreateDevice(this, Adapter, DeviceType, hFocusWindow, BehaviorFlags, pPP, ppDevice)  [7 dwords]
template<bool Extended>
void d3d9_create_device(X86Context& c, std::uint8_t* b) {
    enter(c, Extended ? "IDirect3D9Ex::CreateDeviceEx" : "IDirect3D9::CreateDevice");
    const auto& obj = object(arg(c, b, 0), ComObject::D3D9);
    auto* d3d = static_cast<IDirect3D9*>(obj.real);
    constexpr unsigned nargs = Extended ? 8 : 7;
    const UINT adapter = arg(c, b, 1); const auto type = static_cast<D3DDEVTYPE>(arg(c, b, 2));
    const u32 focus = arg(c, b, 3); const DWORD flags = arg(c, b, 4); const u32 pp_g = arg(c, b, 5), out_g = arg(c, b, nargs - 1);
    if (!pp_g || !out_g || (Extended && !obj.extended)) { ret(c, b, static_cast<u32>(D3DERR_INVALIDCALL), nargs); return; }
    GuestPresentParams g{}; read_guest(b, pp_g, &g, sizeof g);
    D3DPRESENT_PARAMETERS h{};
    h.BackBufferWidth = g.BackBufferWidth; h.BackBufferHeight = g.BackBufferHeight;
    h.BackBufferFormat = static_cast<D3DFORMAT>(g.BackBufferFormat); h.BackBufferCount = g.BackBufferCount;
    h.MultiSampleType = static_cast<D3DMULTISAMPLE_TYPE>(g.MultiSampleType); h.MultiSampleQuality = g.MultiSampleQuality;
    h.SwapEffect = static_cast<D3DSWAPEFFECT>(g.SwapEffect);
    h.hDeviceWindow = static_cast<HWND>(native_hwnd(g.hDeviceWindow ? g.hDeviceWindow : focus));   // handle convidado -> SDL_Window*
    h.Windowed = g.Windowed; h.EnableAutoDepthStencil = g.EnableAutoDepthStencil;
    h.AutoDepthStencilFormat = static_cast<D3DFORMAT>(g.AutoDepthStencilFormat); h.Flags = g.Flags;
    h.FullScreen_RefreshRateInHz = g.FullScreen_RefreshRateInHz; h.PresentationInterval = g.PresentationInterval;
    IDirect3DDevice9* dev = nullptr;
    const auto focus_window = static_cast<HWND>(native_hwnd(focus));
    HRESULT hr;
    if constexpr (Extended) {
        static_assert(sizeof(D3DDISPLAYMODEEX) == 24);
        D3DDISPLAYMODEEX mode{};
        const u32 mode_g = arg(c, b, 6);
        if (mode_g) read_guest(b, mode_g, &mode, sizeof(mode));
        IDirect3DDevice9Ex* ex = nullptr;
        hr = static_cast<IDirect3D9Ex*>(obj.real)->CreateDeviceEx(
            adapter, type, focus_window, flags, &h, mode_g ? &mode : nullptr, &ex);
        dev = ex;
    } else {
        hr = d3d->CreateDevice(adapter, type, focus_window, flags, &h, &dev);
    }
    if (SUCCEEDED(hr) && dev) {
        g.BackBufferWidth = h.BackBufferWidth; g.BackBufferHeight = h.BackBufferHeight;       // D3D9 devolve valores resolvidos
        g.BackBufferFormat = h.BackBufferFormat; g.BackBufferCount = h.BackBufferCount;
        g.MultiSampleType = h.MultiSampleType; g.SwapEffect = h.SwapEffect; g.Windowed = h.Windowed;
        g.PresentationInterval = h.PresentationInterval;                                       // hDeviceWindow permanece o handle convidado
        write_guest(b, pp_g, &g, sizeof g);
        dfd_store32(b, out_g, make_object(ComObject::Device, dev, Extended));                          // só o endereço convidado vai para a memória do convidado
    } else dfd_store32(b, out_g, 0);
    ret(c, b, static_cast<u32>(hr), nargs);
}

// ---- leitura do pixel (0,0) do back buffer antes do Present: confere o que o DXVK realmente desenhou
bool read_pixels(IDirect3DDevice9* dev, u32& background, u32* triangle, bool indexed_quad) {
    IDirect3DSurface9 *bb = nullptr, *sys = nullptr; bool ok = false;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return false;
    D3DSURFACE_DESC d{};
    if (SUCCEEDED(bb->GetDesc(&d)) &&
        SUCCEEDED(dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) && sys) {
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(dev->GetRenderTargetData(bb, sys)) && SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            auto* bits = static_cast<const std::uint8_t*>(lr.pBits);
            std::memcpy(&background, bits, sizeof(background));
            ok = !triangle || (d.Width > 100 && d.Height > 100 && lr.Pitch >= 404);
            if (triangle && ok)
                std::memcpy(triangle, bits + 100 * lr.Pitch + 100 * sizeof(u32), sizeof(u32));
            if (ok && indexed_quad) {
                struct Pixel { unsigned x, y; u32 expected; };
                const Pixel points[] = {
                    {96, 96, 0x00FF00}, {256, 96, 0x00FFFF},
                    {60, 96, background}, {132, 96, background}, {96, 60, background}, {96, 132, background},
                    {220, 96, background}, {292, 96, background}, {256, 60, background}, {256, 132, background},
                    {400, 200, background}
                };
                for (const auto& point : points) {
                    u32 pixel = 0;
                    if (point.x >= d.Width || point.y >= d.Height || lr.Pitch < 0 ||
                        static_cast<unsigned>(lr.Pitch) < (point.x + 1u) * sizeof(u32)) {
                        ok = false;
                        break;
                    }
                    std::memcpy(&pixel, bits + point.y * static_cast<unsigned>(lr.Pitch) +
                        point.x * sizeof(u32), sizeof(pixel));
                    if ((pixel & 0x00FFFFFF) != (point.expected & 0x00FFFFFF)) {
                        std::fprintf(stderr, "[ERRO] Quad indexado: pixel(%u,%u)=0x%06X esperado=0x%06X\n",
                            point.x, point.y, pixel & 0x00FFFFFF, point.expected & 0x00FFFFFF);
                        ok = false;
                        break;
                    }
                }
            }
            sys->UnlockRect();
        }
        sys->Release();
    }
    bb->Release();
    return ok;
}

void dev_begin_scene(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::BeginScene");
    ret(c, b, static_cast<u32>(static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real)->BeginScene()), 1);
}
void dev_end_scene(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::EndScene");
    ret(c, b, static_cast<u32>(static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real)->EndScene()), 1);
}
// ---- Clear(this, Count, pRects, Flags, Color, Z, Stencil)  [7 dwords]; Z é um float de 32 bits em um dword da pilha
void dev_clear(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::Clear");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const DWORD count = arg(c, b, 1); const u32 rects_g = arg(c, b, 2); const DWORD flags = arg(c, b, 3);
    const D3DCOLOR color = arg(c, b, 4); const u32 zbits = arg(c, b, 5); const DWORD stencil = arg(c, b, 6);
    float z; std::memcpy(&z, &zbits, 4);
    if (count > 4096 || (count && !rects_g)) { ret(c, b, static_cast<u32>(D3DERR_INVALIDCALL), 7); return; }
    std::vector<D3DRECT> rects(count);
    if (count) read_guest(b, rects_g, rects.data(), count * sizeof(D3DRECT));
    if (flags & D3DCLEAR_TARGET) rt().last_color = color;
    if (rt().trace) std::fprintf(stderr, "[DFD]   Clear flags=0x%x color=0x%08X z=%g\n", flags, color, z);
    ret(c, b, static_cast<u32>(dev->Clear(count, count ? rects.data() : nullptr, flags, color, z, stencil)), 7);
}
// ---- Present(this, pSrc, pDst, hDestWindowOverride, pDirtyRegion)  [5 dwords]
template<bool Extended>
void dev_present(X86Context& c, std::uint8_t* b) {
    enter(c, Extended ? "IDirect3DDevice9Ex::PresentEx" : "IDirect3DDevice9::Present");
    const auto& obj = object(arg(c, b, 0), ComObject::Device);
    auto* dev = static_cast<IDirect3DDevice9*>(obj.real);
    constexpr unsigned nargs = Extended ? 6 : 5;
    if (Extended && !obj.extended) {
        ret(c, b, static_cast<u32>(D3DERR_INVALIDCALL), nargs);
        return;
    }
    const u32 src_g = arg(c, b, 1), dst_g = arg(c, b, 2), wnd_g = arg(c, b, 3), dirty_g = arg(c, b, 4);
    if (dirty_g) throw std::runtime_error("Present com pDirtyRegion ainda não suportado");
    RECT s{}, d{};
    if (src_g) read_guest(b, src_g, &s, sizeof s);
    if (dst_g) read_guest(b, dst_g, &d, sizeof d);
    auto& r = rt();
    if (r.verify) {                                   // antes do Present: com SwapEffect DISCARD o conteúdo pós-Present é indefinido
        u32 px = 0;
        u32 triangle = 0;
        if (!read_pixels(dev, px, r.verify_triangle ? &triangle : nullptr, r.verify_indexed_quad)) throw std::runtime_error("verificação: leitura do back buffer falhou");
        const u32 want = r.expect_mul ? (0xFF000000u | ((r.presents * r.expect_mul) << 16) | (255u - r.presents * r.expect_mul)) : r.last_color;
        if (r.trace || r.presents % 30 == 0) std::fprintf(stderr, "[DFD] frame %u: pixel(0,0)=0x%06X esperado=0x%06X cor-do-Clear=0x%06X\n", r.presents, px & 0xFFFFFF, want & 0xFFFFFF, r.last_color & 0xFFFFFF);
        if ((px & 0xFFFFFF) != (want & 0xFFFFFF) || (r.last_color & 0xFFFFFF) != (want & 0xFFFFFF))
            throw std::runtime_error("verificação: pixel/cor divergem do esperado no frame " + std::to_string(r.presents));
        if (r.verify_triangle && (triangle & 0xFFFFFF) != 0x00FF00)
            throw std::runtime_error("O pixel interno do triângulo não ficou verde");
        if (r.verify_triangle)
            std::fprintf(stderr, "[DFD] triângulo: fundo=0x%06X interior=0x%06X\n",
                         px & 0xFFFFFF, triangle & 0xFFFFFF);
        ++r.verified;
    }
    const auto wnd = static_cast<HWND>(native_hwnd(wnd_g));
    HRESULT hr;
    if constexpr (Extended)
        hr = static_cast<IDirect3DDevice9Ex*>(obj.real)->PresentEx(
            src_g ? &s : nullptr, dst_g ? &d : nullptr, wnd, nullptr, arg(c, b, 5));
    else
        hr = dev->Present(src_g ? &s : nullptr, dst_g ? &d : nullptr, wnd, nullptr);
    if (FAILED(hr)) throw std::runtime_error("Present falhou: HRESULT 0x" + hx(static_cast<u32>(hr)));
    ++r.presents;
    if (r.window) {
        r.window->presented();
        r.window->pump();
    }
    ret(c, b, static_cast<u32>(hr), nargs);
}

// O PoC usa exclusivamente vértices pré-transformados com cor difusa.
constexpr DWORD triangle_fvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;
struct TriangleVertex {
    float x, y, z, rhw;
    u32 color;
};
static_assert(sizeof(TriangleVertex) == 20);

void dev_set_fvf(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::SetFVF");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const auto fvf = arg(c, b, 1);
    if (fvf != triangle_fvf) throw std::runtime_error("SetFVF: formato fora do PoC");
    ret(c, b, static_cast<u32>(dev->SetFVF(fvf)), 2);
}

void dev_draw_primitive_up(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::DrawPrimitiveUP");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const auto vertices_va = arg(c, b, 3);
    if (arg(c, b, 1) != D3DPT_TRIANGLELIST || arg(c, b, 2) != 1 ||
        !vertices_va || arg(c, b, 4) != sizeof(TriangleVertex))
        throw std::runtime_error("DrawPrimitiveUP: esperado um triângulo XYZRHW com cor");
    std::array<TriangleVertex, 3> vertices{};
    read_guest(b, vertices_va, vertices.data(), sizeof(vertices));
    const auto hr = dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, vertices.data(), sizeof(TriangleVertex));
    ret(c, b, static_cast<u32>(hr), 5);
}

constexpr u32 invalid_call = static_cast<u32>(D3DERR_INVALIDCALL);

bool can_allocate_buffer(Runtime& r, u32 length) {
    return length && r.heap_end - r.heap >= 8 &&
        ((std::uint64_t{length} + 3u) & ~std::uint64_t{3}) <= r.heap_end - r.heap - 8;
}

void register_buffer(ComObject::Kind kind, IUnknown* native, u32 length, u32 usage, u32 out) {
    auto& r = rt();
    u32 guest;
    try {
        guest = make_object(kind, native);
    } catch (...) {
        native->Release();
        throw;
    }
    auto& obj = object(guest, kind);
    obj.size = length;
    obj.usage = usage;
    obj.shadow = r.heap;
    r.heap += (length + 3u) & ~3u;
    dfd_store32(r.base, out, guest);
}

void dev_create_vertex_buffer(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::CreateVertexBuffer");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const u32 length = arg(c, b, 1), usage = arg(c, b, 2), out = arg(c, b, 5);
    auto& r = rt();
    if (!out || arg(c, b, 6) || !can_allocate_buffer(r, length)) {
        ret(c, b, invalid_call, 7);
        return;
    }
    dfd_store32(b, out, 0);
    IDirect3DVertexBuffer9* vb = nullptr;
    const HRESULT hr = dev->CreateVertexBuffer(length, usage, arg(c, b, 3),
        static_cast<D3DPOOL>(arg(c, b, 4)), &vb, nullptr);
    if (SUCCEEDED(hr) && vb)
        register_buffer(ComObject::VertexBuffer, vb, length, usage, out);
    ret(c, b, static_cast<u32>(hr), 7);
}

template<ComObject::Kind Kind>
void buffer_lock(X86Context& c, std::uint8_t* b) {
    enter(c, Kind == ComObject::IndexBuffer ? "IDirect3DIndexBuffer9::Lock" : "IDirect3DVertexBuffer9::Lock");
    auto& vb = object(arg(c, b, 0), Kind);
    const u32 offset = arg(c, b, 1), requested = arg(c, b, 2);
    const u32 out = arg(c, b, 3), flags = arg(c, b, 4);
    constexpr u32 modes = D3DLOCK_DISCARD | D3DLOCK_NOOVERWRITE;
    if (!out || vb.lock_size || offset >= vb.size || requested > vb.size - offset ||
        (flags & ~modes) || (flags & modes) == modes ||
        ((flags & modes) && !(vb.usage & D3DUSAGE_DYNAMIC))) {
        ret(c, b, invalid_call, 5);
        return;
    }
    vb.lock_offset = offset;
    vb.lock_size = requested ? requested : vb.size - offset;
    vb.lock_flags = flags;
    std::memset(b + vb.shadow + offset, 0, vb.lock_size);
    dfd_store32(b, out, vb.shadow + offset);
    ret(c, b, D3D_OK, 5);
}

template<ComObject::Kind Kind, class Native>
void buffer_unlock(X86Context& c, std::uint8_t* b) {
    enter(c, Kind == ComObject::IndexBuffer ? "IDirect3DIndexBuffer9::Unlock" : "IDirect3DVertexBuffer9::Unlock");
    auto& vb = object(arg(c, b, 0), Kind);
    if (!vb.lock_size) { ret(c, b, invalid_call, 1); return; }
    auto* real = static_cast<Native*>(vb.real);
    void* destination = nullptr;
    HRESULT hr = real->Lock(vb.lock_offset, vb.lock_size, &destination, vb.lock_flags);
    if (SUCCEEDED(hr)) {
        if (destination)
            std::memcpy(destination, b + vb.shadow + vb.lock_offset, vb.lock_size);
        hr = real->Unlock();
        if (!destination && SUCCEEDED(hr)) hr = D3DERR_INVALIDCALL;
    }
    vb.lock_size = 0;
    ret(c, b, static_cast<u32>(hr), 1);
}

void dev_create_index_buffer(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::CreateIndexBuffer");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const u32 length = arg(c, b, 1), usage = arg(c, b, 2), out = arg(c, b, 5);
    if (!out || arg(c, b, 6) || arg(c, b, 3) != D3DFMT_INDEX16 ||
        (length & 1u) || !can_allocate_buffer(rt(), length)) {
        ret(c, b, invalid_call, 7);
        return;
    }
    dfd_store32(b, out, 0);
    IDirect3DIndexBuffer9* buffer = nullptr;
    const HRESULT hr = dev->CreateIndexBuffer(length, usage, D3DFMT_INDEX16,
        static_cast<D3DPOOL>(arg(c, b, 4)), &buffer, nullptr);
    if (SUCCEEDED(hr) && buffer)
        register_buffer(ComObject::IndexBuffer, buffer, length, usage, out);
    ret(c, b, static_cast<u32>(hr), 7);
}

void dev_set_indices(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::SetIndices");
    auto& device = object(arg(c, b, 0), ComObject::Device);
    auto* dev = static_cast<IDirect3DDevice9*>(device.real);
    const u32 handle = arg(c, b, 1);
    auto* buffer = handle ? static_cast<IDirect3DIndexBuffer9*>(object(handle, ComObject::IndexBuffer).real) : nullptr;
    const HRESULT hr = dev->SetIndices(buffer);
    if (SUCCEEDED(hr)) device.index_buffer = handle;
    ret(c, b, static_cast<u32>(hr), 2);
}

void dev_draw_indexed(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::DrawIndexedPrimitive");
    auto& device = object(arg(c, b, 0), ComObject::Device);
    auto* dev = static_cast<IDirect3DDevice9*>(device.real);
    const auto type = static_cast<D3DPRIMITIVETYPE>(arg(c, b, 1));
    const u32 start = arg(c, b, 5), primitives = arg(c, b, 6);
    const auto it = rt().com.find(device.index_buffer);
    if (type != D3DPT_TRIANGLELIST || it == rt().com.end() || it->second.lock_size) {
        ret(c, b, invalid_call, 7);
        return;
    }
    const auto offset = std::uint64_t{start} * 2;
    const auto count = std::uint64_t{primitives} * 3;
    if (offset + count * 2 > it->second.size) {
        ret(c, b, invalid_call, 7);
        return;
    }
    if (rt().trace || (rt().verify_indexed_quad && rt().presents == 0))
        std::cerr << "[DFD] Índices: buffer=0x" << hx(device.index_buffer) << " offset=" << offset
                  << " tipo=UINT16 count=" << count << " tamanho=" << it->second.size << '\n';
    ret(c, b, static_cast<u32>(dev->DrawIndexedPrimitive(type,
        static_cast<std::int32_t>(arg(c, b, 2)), arg(c, b, 3), arg(c, b, 4), start, primitives)), 7);
}

void dev_set_stream_source(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::SetStreamSource");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const u32 handle = arg(c, b, 2);
    auto* vb = handle ? static_cast<IDirect3DVertexBuffer9*>(object(handle, ComObject::VertexBuffer).real) : nullptr;
    ret(c, b, static_cast<u32>(dev->SetStreamSource(arg(c, b, 1), vb, arg(c, b, 3), arg(c, b, 4))), 5);
}

void dev_draw_primitive(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::DrawPrimitive");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const auto type = static_cast<D3DPRIMITIVETYPE>(arg(c, b, 1));
    ret(c, b, static_cast<u32>(dev->DrawPrimitive(type, arg(c, b, 2), arg(c, b, 3))), 4);
}

void dev_set_render_state(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::SetRenderState");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    ret(c, b, static_cast<u32>(dev->SetRenderState(
        static_cast<D3DRENDERSTATETYPE>(arg(c, b, 1)), arg(c, b, 2))), 3);
}

// ---- slots sem implementação: trap explícito, nunca sucesso silencioso
template <unsigned Iface, unsigned Slot> void unimplemented(X86Context& c, std::uint8_t*) {
    throw std::runtime_error(std::string(Iface == 3 ? "IDirect3DIndexBuffer9" : Iface == 2 ? "IDirect3DVertexBuffer9" : Iface == 1 ? "IDirect3DDevice9" : "IDirect3D9") + " slot " + std::to_string(Slot) + " não implementado (eip=0x" + hx(c.eip_atual) + ")");
}
template <unsigned Iface, unsigned... I> std::array<X86Handler, sizeof...(I)> traps(std::integer_sequence<unsigned, I...>) {
    return {&unimplemented<Iface, I>...};
}
template <std::size_t N> u32 alloc_vtable(Runtime& r, const std::array<X86Handler, N>& h) {
    if (r.heap + 4 * N > r.heap_end) throw std::runtime_error("heap do convidado esgotado");
    const u32 v = r.heap; r.heap += static_cast<u32>(4 * N);
    for (std::size_t i = 0; i < N; ++i) dfd_store32(r.base, v + static_cast<u32>(4 * i), alloc_thunk(r, h[i]));
    return v;
}
// Itanium ABI (Linux x64): ponteiro para método virtual = 1 + deslocamento na vtable. Confere os índices contra os headers reais.
#ifndef __ANDROID__
template <class M> unsigned vslot(M m) {
    static_assert(sizeof(M) == 2 * sizeof(void*));
    std::uintptr_t w[2]; std::memcpy(w, &m, sizeof m); return static_cast<unsigned>((w[0] - 1) / sizeof(void*));
}
void check_layout() {
    const struct { unsigned got, want; const char* name; } k[] = {
        {vslot(&IDirect3D9::AddRef), 1, "IDirect3D9::AddRef"}, {vslot(&IDirect3D9::Release), 2, "IDirect3D9::Release"},
        {vslot(&IDirect3D9::CreateDevice), 16, "IDirect3D9::CreateDevice"},
        {vslot(&IDirect3D9Ex::CreateDeviceEx), 20, "CreateDeviceEx"},
        {vslot(&IDirect3DDevice9Ex::PresentEx), 121, "PresentEx"},
        {vslot(&IDirect3DDevice9::Release), 2, "IDirect3DDevice9::Release"}, {vslot(&IDirect3DDevice9::Present), 17, "Present"},
        {vslot(&IDirect3DDevice9::GetBackBuffer), 18, "GetBackBuffer"}, {vslot(&IDirect3DDevice9::BeginScene), 41, "BeginScene"},
        {vslot(&IDirect3DDevice9::EndScene), 42, "EndScene"}, {vslot(&IDirect3DDevice9::Clear), 43, "Clear"},
        {vslot(&IDirect3DDevice9::DrawPrimitiveUP), 83, "DrawPrimitiveUP"},
        {vslot(&IDirect3DDevice9::SetFVF), 89, "SetFVF"},
        {vslot(&IDirect3DDevice9::CreateVertexBuffer), 26, "CreateVertexBuffer"},
        {vslot(&IDirect3DDevice9::SetRenderState), 57, "SetRenderState"},
        {vslot(&IDirect3DDevice9::DrawPrimitive), 81, "DrawPrimitive"},
        {vslot(&IDirect3DDevice9::SetStreamSource), 100, "SetStreamSource"},
        {vslot(&IDirect3DVertexBuffer9::Lock), 11, "VertexBuffer::Lock"},
        {vslot(&IDirect3DVertexBuffer9::Unlock), 12, "VertexBuffer::Unlock"},
        {vslot(&IDirect3DDevice9::CreateIndexBuffer), 27, "CreateIndexBuffer"},
        {vslot(&IDirect3DDevice9::DrawIndexedPrimitive), 82, "DrawIndexedPrimitive"},
        {vslot(&IDirect3DDevice9::SetIndices), 104, "SetIndices"},
        {vslot(&IDirect3DIndexBuffer9::Lock), 11, "IndexBuffer::Lock"},
        {vslot(&IDirect3DIndexBuffer9::Unlock), 12, "IndexBuffer::Unlock"}};
    for (const auto& e : k)
        if (e.got != e.want) throw std::runtime_error(std::string("índice de vtable diverge dos headers: ") + e.name + " = " + std::to_string(e.got));
}
#endif
}  // namespace

u32 alloc_thunk(Runtime& r, X86Handler h) {
    const u32 a = r.thunk; r.thunk += 16;
    dfd_register(*r.table, a, h);                    // mesma tabela que x86_icall/dfd_lookup consultam
    return a;
}
void init_d3d9(Runtime& r, ImportTable& imports) {
#ifndef __ANDROID__
    check_layout();
#endif
    g_rt = &r;
    auto d3d = traps<0>(std::make_integer_sequence<unsigned, 22>{});
    d3d[1] = &com_addref; d3d[2] = &com_release; d3d[16] = &d3d9_create_device<false>; d3d[20] = &d3d9_create_device<true>;
    auto dev = traps<1>(std::make_integer_sequence<unsigned, 134>{});
    dev[1] = &com_addref; dev[2] = &com_release; dev[17] = &dev_present<false>; dev[121] = &dev_present<true>;
    dev[41] = &dev_begin_scene; dev[42] = &dev_end_scene; dev[43] = &dev_clear;
    dev[83] = &dev_draw_primitive_up; dev[89] = &dev_set_fvf;
    dev[26] = &dev_create_vertex_buffer; dev[57] = &dev_set_render_state;
    dev[81] = &dev_draw_primitive; dev[100] = &dev_set_stream_source;
    auto vb = traps<2>(std::make_integer_sequence<unsigned, 14>{});
    vb[1] = &com_addref; vb[2] = &com_release; vb[11] = &buffer_lock<ComObject::VertexBuffer>;
    vb[12] = &buffer_unlock<ComObject::VertexBuffer, IDirect3DVertexBuffer9>;
    auto ib = traps<3>(std::make_integer_sequence<unsigned, 14>{});
    ib[1] = &com_addref; ib[2] = &com_release;
    ib[11] = &buffer_lock<ComObject::IndexBuffer>;
    ib[12] = &buffer_unlock<ComObject::IndexBuffer, IDirect3DIndexBuffer9>;
    dev[27] = &dev_create_index_buffer; dev[82] = &dev_draw_indexed; dev[104] = &dev_set_indices;
    r.vtbl_ib = alloc_vtable(r, ib);
    r.vtbl_d3d9 = alloc_vtable(r, d3d); r.vtbl_dev = alloc_vtable(r, dev); r.vtbl_vb = alloc_vtable(r, vb);
    imports["d3d9.dll!direct3dcreate9"] = &hle_Direct3DCreate9;
    imports["d3d9.dll!direct3dcreate9ex"] = &hle_Direct3DCreate9Ex;
}
void release_all(Runtime& r) {
    for (auto kind : {ComObject::IndexBuffer, ComObject::VertexBuffer, ComObject::Device, ComObject::D3D9})
        for (auto it = r.com.begin(); it != r.com.end();) {
            if (it->second.kind != kind) { ++it; continue; }
            for (unsigned ref = 0; ref < it->second.guest_refs; ++ref)
                static_cast<IUnknown*>(it->second.real)->Release();
            it = r.com.erase(it);
        }
    if (g_rt == &r) g_rt = nullptr;
}
}  // namespace dfd::hle
