#include "hle.hpp"
#include <d3d9.h>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace cars::hle {
Runtime* g_rt = nullptr;
std::string lower(std::string s) { for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
namespace {
Runtime& rt() { return *g_rt; }
std::string hx(u32 v) { char b[16]; std::snprintf(b, sizeof b, "%08X", v); return b; }

// ---- convenção x86 (stdcall): argumentos na pilha do convidado; [esp] = retorno; o callee desempilha 4 + 4*n.
u32 arg(X86Context& c, std::uint8_t* b, unsigned i) { return cars_load32(b, c.esp + 4 + 4 * i); }
void ret(X86Context& c, std::uint8_t* b, u32 eax, unsigned nargs) {
    c.eax = eax; c.eip_atual = cars_load32(b, c.esp); c.esp += 4 + 4 * nargs;   // espelha o RET imm16 do gerador
}
void enter(X86Context& c, const char* name) {
    auto& r = rt();
    if(r.unicorn_execution){
        // Unicorn stops at the registered thunk. The saved x86 return address
        // must belong to an executable section of the original image.
        if(c.eip_atual<0x7f000000u||c.eip_atual>=r.thunk||((c.eip_atual-0x7f000000u)&15)||
           !cars_lookup(c,c.eip_atual)||!r.mapped||!r.mapped(c.esp,4))
            throw std::runtime_error(std::string("HLE ")+name+": invalid Unicorn thunk/stack");
        const auto caller=cars_load32(r.base,c.esp);
        bool executable=false;
        for(const auto& region:r.code_regions)if(caller>=region.first&&caller<region.end){executable=true;break;}
        if(!executable)throw std::runtime_error(std::string("HLE ")+name+": invalid executable return address 0x"+hx(caller));
        if(r.trace)std::fprintf(stderr,"[D3D9] %s thunk=0x%s return=0x%s\n",name,hx(c.eip_atual).c_str(),hx(caller).c_str());
        return;
    }
    if (r.text_end && (c.eip_atual < r.text_begin || c.eip_atual >= r.text_end))
        throw std::runtime_error(std::string("HLE ") + name + " chamado fora do .text recompilado, eip=0x" + hx(c.eip_atual));
    if (r.trace) std::fprintf(stderr, "[CARS] %-32s call-site=0x%s esp=0x%s\n", name, hx(c.eip_atual).c_str(), hx(c.esp).c_str());
}
void read_guest(std::uint8_t* b, u32 addr, void* dst, std::size_t n) {
    if (std::uint64_t{addr} + n > (std::uint64_t{1} << 32) || (rt().mapped && !rt().mapped(addr,n))) throw std::runtime_error("leitura fora do espaço convidado");
    std::memcpy(dst, b + addr, n);
}
void write_guest(std::uint8_t* b, u32 addr, const void* src, std::size_t n) {
    if (std::uint64_t{addr} + n > (std::uint64_t{1} << 32) || (rt().mapped && !rt().mapped(addr,n))) throw std::runtime_error("escrita fora do espaço convidado");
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
u32 make_object(ComObject::Kind kind, void* real) {   // 8 bytes no convidado: [vtbl][reservado]; o ponteiro real fica no host
    auto& r = rt();
    if (r.heap + 8 > r.heap_end) throw std::runtime_error("heap do convidado esgotado");
    const u32 g = r.heap; r.heap += 8;
    cars_store32(r.base, g, kind == ComObject::D3D9 ? r.vtbl_d3d9 :
                      kind == ComObject::Device ? r.vtbl_dev :
                      kind == ComObject::VertexBuffer ? r.vtbl_vb : r.vtbl_ib);
    cars_store32(r.base, g + 4, 0);
    r.com[g] = {kind, real};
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
    if (--it->second.guest_refs == 0) { cars_store32(b, g, 0); rt().com.erase(it); }     // vtbl zerada: uso após Release vira trap, não UB silencioso
    ret(c, b, static_cast<u32>(n), 1);
}

// ---- Direct3DCreate9(UINT)  [stdcall, 1 arg]
void hle_Direct3DCreate9(X86Context& c, std::uint8_t* b) {
    enter(c, "d3d9!Direct3DCreate9");
    void* real = rt().create_d3d9 ? rt().create_d3d9(arg(c, b, 0)) : nullptr;
    ret(c, b, real ? make_object(ComObject::D3D9, real) : 0, 1);
}

void d3d9_adapter_count(X86Context& c,std::uint8_t* b){
    enter(c,"IDirect3D9::GetAdapterCount");
    auto* d3d=static_cast<IDirect3D9*>(object(arg(c,b,0),ComObject::D3D9).real);
    ret(c,b,d3d->GetAdapterCount(),1);
}
// Adapter queries forward the actual backend capability results. Never invent
// successful support for a format, depth buffer, or multisample mode.
IDirect3D9* factory(X86Context& c,std::uint8_t* b,const char* name){
    enter(c,name);
    return static_cast<IDirect3D9*>(object(arg(c,b,0),ComObject::D3D9).real);
}
D3DFORMAT fmt(X86Context& c,std::uint8_t* b,unsigned i){return static_cast<D3DFORMAT>(arg(c,b,i));}
D3DDEVTYPE dtype(X86Context& c,std::uint8_t* b){return static_cast<D3DDEVTYPE>(arg(c,b,2));}
bool output_ok(u32 a,std::size_t n){return a&&std::uint64_t(a)+n<=0x100000000ull&&(!rt().mapped||rt().mapped(a,n));}
// PE32 layout is 1100 bytes of fields; do not copy host alignment padding.
void adapter_identifier(X86Context& c,std::uint8_t* b){
    auto* f=factory(c,b,"IDirect3D9::GetAdapterIdentifier");
    const auto out=arg(c,b,3);
    if(!output_ok(out,1100))return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),4);
    D3DADAPTER_IDENTIFIER9 id{};
    const auto hr=f->GetAdapterIdentifier(arg(c,b,1),arg(c,b,2),&id);
    if(SUCCEEDED(hr)){
        std::array<std::uint8_t,1100> data{};
        std::memcpy(data.data(),id.Driver,512);
        std::memcpy(data.data()+512,id.Description,512);
        std::memcpy(data.data()+1024,id.DeviceName,32);
        static_assert(sizeof(id.DriverVersion)==8 && sizeof(id.DeviceIdentifier)==16);
        std::memcpy(data.data()+1056,&id.DriverVersion,8);
        const u32 ids[]={id.VendorId,id.DeviceId,id.SubSysId,id.Revision};
        std::memcpy(data.data()+1064,ids,16);
        std::memcpy(data.data()+1080,&id.DeviceIdentifier,16);
        std::memcpy(data.data()+1096,&id.WHQLLevel,4);
        write_guest(b,out,data.data(),data.size());
        if(rt().trace)std::fprintf(stderr,"[D3D9] adapter %.512s vendor=%04x device=%04x\n",id.Description,static_cast<unsigned>(id.VendorId),static_cast<unsigned>(id.DeviceId));
    }
    ret(c,b,static_cast<u32>(hr),4);
}
void adapter_modes(X86Context& c,std::uint8_t* b){
    auto* f=factory(c,b,"IDirect3D9::GetAdapterModeCount");
    ret(c,b,f->GetAdapterModeCount(arg(c,b,1),fmt(c,b,2)),3);
}
void adapter_display(X86Context& c,std::uint8_t* b,bool enumerate){
    auto* f=factory(c,b,enumerate?"IDirect3D9::EnumAdapterModes":"IDirect3D9::GetAdapterDisplayMode");
    const unsigned argc=enumerate?5:3;
    const auto out=arg(c,b,argc-1);
    if(!output_ok(out,16))return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),argc);
    D3DDISPLAYMODE m{};
    const auto hr=enumerate?f->EnumAdapterModes(arg(c,b,1),fmt(c,b,2),arg(c,b,3),&m):f->GetAdapterDisplayMode(arg(c,b,1),&m);
    if(SUCCEEDED(hr)){
        const u32 words[]={m.Width,m.Height,m.RefreshRate,static_cast<u32>(m.Format)};
        write_guest(b,out,words,sizeof(words));
        if(rt().trace)std::fprintf(stderr,"[D3D9] mode %ux%u refresh=%u format=%u\n",words[0],words[1],words[2],words[3]);
    }
    ret(c,b,static_cast<u32>(hr),argc);
}
void adapter_enum(X86Context& c,std::uint8_t* b){adapter_display(c,b,true);}
void adapter_current(X86Context& c,std::uint8_t* b){adapter_display(c,b,false);}
void check_type(X86Context& c,std::uint8_t* b){
    auto* f=factory(c,b,"IDirect3D9::CheckDeviceType");
    ret(c,b,static_cast<u32>(f->CheckDeviceType(arg(c,b,1),dtype(c,b),fmt(c,b,3),fmt(c,b,4),arg(c,b,5)!=0)),6);
}
void check_format(X86Context& c,std::uint8_t* b){
    auto* f=factory(c,b,"IDirect3D9::CheckDeviceFormat");
    ret(c,b,static_cast<u32>(f->CheckDeviceFormat(arg(c,b,1),dtype(c,b),fmt(c,b,3),arg(c,b,4),static_cast<D3DRESOURCETYPE>(arg(c,b,5)),fmt(c,b,6))),7);
}
void check_samples(X86Context& c,std::uint8_t* b){
    auto* f=factory(c,b,"IDirect3D9::CheckDeviceMultiSampleType");
    const auto out=arg(c,b,6);
    if(out&&!output_ok(out,4))return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),7);
    DWORD levels=0;
    const auto hr=f->CheckDeviceMultiSampleType(arg(c,b,1),dtype(c,b),fmt(c,b,3),arg(c,b,4)!=0,static_cast<D3DMULTISAMPLE_TYPE>(arg(c,b,5)),out?&levels:nullptr);
    if(out&&SUCCEEDED(hr))cars_store32(b,out,levels);
    ret(c,b,static_cast<u32>(hr),7);
}
void check_depth(X86Context& c,std::uint8_t* b){
    auto* f=factory(c,b,"IDirect3D9::CheckDepthStencilMatch");
    ret(c,b,static_cast<u32>(f->CheckDepthStencilMatch(arg(c,b,1),dtype(c,b),fmt(c,b,3),fmt(c,b,4),fmt(c,b,5))),6);
}
void check_conversion(X86Context& c,std::uint8_t* b){
    auto* f=factory(c,b,"IDirect3D9::CheckDeviceFormatConversion");
    ret(c,b,static_cast<u32>(f->CheckDeviceFormatConversion(arg(c,b,1),dtype(c,b),fmt(c,b,3),fmt(c,b,4))),5);
}

// D3DCAPS9 has only 32-bit scalar fields and nested 32-bit scalar structs.
static_assert(sizeof(D3DCAPS9)==304, "D3DCAPS9 PE32 ABI");
static_assert(offsetof(D3DCAPS9,MaxPrimitiveCount)==180 && offsetof(D3DCAPS9,MaxStreams)==188);
void adapter_caps(X86Context& c,std::uint8_t* b){
    auto* f=factory(c,b,"IDirect3D9::GetDeviceCaps");
    const auto out=arg(c,b,3);
    if(!output_ok(out,sizeof(D3DCAPS9)))return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),4);
    D3DCAPS9 caps{};
    const auto hr=f->GetDeviceCaps(arg(c,b,1),dtype(c,b),&caps);
    if(SUCCEEDED(hr)){
        write_guest(b,out,&caps,sizeof(caps));
        if(rt().trace)std::fprintf(stderr,"[D3D9] caps textures=%ux%u streams=%u VS=%08x PS=%08x\n",static_cast<unsigned>(caps.MaxTextureWidth),static_cast<unsigned>(caps.MaxTextureHeight),static_cast<unsigned>(caps.MaxStreams),static_cast<unsigned>(caps.VertexShaderVersion),static_cast<unsigned>(caps.PixelShaderVersion));
    }
    ret(c,b,static_cast<u32>(hr),4);
}
void device_caps(X86Context& c,std::uint8_t* b){
    enter(c,"IDirect3DDevice9::GetDeviceCaps");
    auto* d=static_cast<IDirect3DDevice9*>(object(arg(c,b,0),ComObject::Device).real);
    const auto out=arg(c,b,1);
    if(!output_ok(out,sizeof(D3DCAPS9)))return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),2);
    D3DCAPS9 caps{};
    const auto hr=d->GetDeviceCaps(&caps);
    if(SUCCEEDED(hr))write_guest(b,out,&caps,sizeof(caps));
    ret(c,b,static_cast<u32>(hr),2);
}

// ---- IDirect3D9::CreateDevice(this, Adapter, DeviceType, hFocusWindow, BehaviorFlags, pPP, ppDevice)  [7 dwords]
void d3d9_create_device(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3D9::CreateDevice");
    auto* d3d = static_cast<IDirect3D9*>(object(arg(c, b, 0), ComObject::D3D9).real);
    const UINT adapter = arg(c, b, 1); const auto type = static_cast<D3DDEVTYPE>(arg(c, b, 2));
    const u32 focus = arg(c, b, 3); const DWORD flags = arg(c, b, 4); const u32 pp_g = arg(c, b, 5), out_g = arg(c, b, 6);
    const auto valid=[&](u32 p,std::size_t n){return p&&std::uint64_t(p)+n<=0x100000000ull&&(!rt().mapped||rt().mapped(p,n));};
    if(!valid(out_g,4)){if(rt().trace)std::fprintf(stderr,"[D3D9] CreateDevice invalid output pointer\n");ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),7);return;}
    cars_store32(b,out_g,0);
    if(!valid(pp_g,sizeof(GuestPresentParams))){if(rt().trace)std::fprintf(stderr,"[D3D9] CreateDevice invalid present parameters\n");ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),7);return;}
    GuestPresentParams g{}; read_guest(b, pp_g, &g, sizeof g);
    if(rt().trace)std::fprintf(stderr,"[D3D9] CreateDevice request adapter=%u type=%u focus=0x%08X behavior=0x%08X size=%ux%u fmt=%u count=%u msaa=%u quality=%u swap=%u hwnd=0x%08X windowed=%u depth=%u depthfmt=%u flags=0x%08X refresh=%u interval=0x%08X\n",
        adapter,static_cast<u32>(type),focus,flags,g.BackBufferWidth,g.BackBufferHeight,g.BackBufferFormat,g.BackBufferCount,g.MultiSampleType,g.MultiSampleQuality,g.SwapEffect,g.hDeviceWindow,g.Windowed,g.EnableAutoDepthStencil,g.AutoDepthStencilFormat,g.Flags,g.FullScreen_RefreshRateInHz,g.PresentationInterval);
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
    HRESULT hr = d3d->CreateDevice(adapter, type, static_cast<HWND>(native_hwnd(focus)), flags, &h, &dev);
    if(SUCCEEDED(hr)&&!dev)hr=D3DERR_INVALIDCALL;
    if(rt().trace)std::fprintf(stderr,"[D3D9] CreateDevice result hr=0x%08X device=%s\n",static_cast<u32>(hr),dev?"created":"null");
    if (SUCCEEDED(hr) && dev) {
        g.BackBufferWidth = h.BackBufferWidth; g.BackBufferHeight = h.BackBufferHeight;       // D3D9 devolve valores resolvidos
        g.BackBufferFormat = h.BackBufferFormat; g.BackBufferCount = h.BackBufferCount;
        g.MultiSampleType = h.MultiSampleType; g.SwapEffect = h.SwapEffect; g.Windowed = h.Windowed;
        g.PresentationInterval = h.PresentationInterval;                                       // hDeviceWindow permanece o handle convidado
        write_guest(b, pp_g, &g, sizeof g);
        cars_store32(b, out_g, make_object(ComObject::Device, dev));                          // só o endereço convidado vai para a memória do convidado
    } else cars_store32(b, out_g, 0);
    ret(c, b, static_cast<u32>(hr), 7);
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
    if (rt().trace) std::fprintf(stderr, "[CARS]   Clear flags=0x%x color=0x%08X z=%g\n", flags, color, z);
    ret(c, b, static_cast<u32>(dev->Clear(count, count ? rects.data() : nullptr, flags, color, z, stencil)), 7);
}
// ---- Present(this, pSrc, pDst, hDestWindowOverride, pDirtyRegion)  [5 dwords]
void dev_present(X86Context& c, std::uint8_t* b) {
    enter(c, "IDirect3DDevice9::Present");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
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
        if (r.trace || r.presents % 30 == 0) std::fprintf(stderr, "[CARS] frame %u: pixel(0,0)=0x%06X esperado=0x%06X cor-do-Clear=0x%06X\n", r.presents, px & 0xFFFFFF, want & 0xFFFFFF, r.last_color & 0xFFFFFF);
        if ((px & 0xFFFFFF) != (want & 0xFFFFFF) || (r.last_color & 0xFFFFFF) != (want & 0xFFFFFF))
            throw std::runtime_error("verificação: pixel/cor divergem do esperado no frame " + std::to_string(r.presents));
        if (r.verify_triangle && (triangle & 0xFFFFFF) != 0x00FF00)
            throw std::runtime_error("O pixel interno do triângulo não ficou verde");
        if (r.verify_triangle)
            std::fprintf(stderr, "[CARS] triângulo: fundo=0x%06X interior=0x%06X\n",
                         px & 0xFFFFFF, triangle & 0xFFFFFF);
        ++r.verified;
    }
    const HRESULT hr = dev->Present(src_g ? &s : nullptr, dst_g ? &d : nullptr, static_cast<HWND>(native_hwnd(wnd_g)), nullptr);
    if (FAILED(hr)) throw std::runtime_error("Present falhou: HRESULT 0x" + hx(static_cast<u32>(hr)));
    ++r.presents;
    if(r.measure_thunks){std::lock_guard lock(r.thunk_mutex);++r.thunk_frame;}
    if (r.window) {
        r.window->presented();
        r.window->pump();
    }
    ret(c, b, static_cast<u32>(hr), 5);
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
    cars_store32(r.base, out, guest);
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
    cars_store32(b, out, 0);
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
    cars_store32(b, out, vb.shadow + offset);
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
    cars_store32(b, out, 0);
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
        std::cerr << "[CARS] Índices: buffer=0x" << hx(device.index_buffer) << " offset=" << offset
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
    for (std::size_t i = 0; i < N; ++i) cars_store32(r.base, v + static_cast<u32>(4 * i), alloc_thunk(r, h[i]));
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
        {vslot(&IDirect3D9::GetAdapterCount), 4, "IDirect3D9::GetAdapterCount"},
        {vslot(&IDirect3D9::GetAdapterIdentifier),5,"GetAdapterIdentifier"},
        {vslot(&IDirect3D9::GetAdapterModeCount),6,"GetAdapterModeCount"},
        {vslot(&IDirect3D9::EnumAdapterModes),7,"EnumAdapterModes"},
        {vslot(&IDirect3D9::GetAdapterDisplayMode),8,"GetAdapterDisplayMode"},
        {vslot(&IDirect3D9::CheckDeviceType),9,"CheckDeviceType"},
        {vslot(&IDirect3D9::CheckDeviceFormat),10,"CheckDeviceFormat"},
        {vslot(&IDirect3D9::CheckDeviceMultiSampleType),11,"CheckDeviceMultiSampleType"},
        {vslot(&IDirect3D9::CheckDepthStencilMatch),12,"CheckDepthStencilMatch"},
        {vslot(&IDirect3D9::CheckDeviceFormatConversion),13,"CheckDeviceFormatConversion"},
        {vslot(&IDirect3D9::GetDeviceCaps),14,"GetDeviceCaps"},
        {vslot(&IDirect3DDevice9::GetDeviceCaps),7,"Device::GetDeviceCaps"},
        {vslot(&IDirect3D9::CreateDevice), 16, "IDirect3D9::CreateDevice"},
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
    cars_register(*r.table, a, h);                    // mesma tabela que x86_icall/cars_lookup consultam
    return a;
}
void init_d3d9(Runtime& r, ImportTable& imports) {
#ifndef __ANDROID__
    check_layout();
#endif
    g_rt = &r;
    auto d3d = traps<0>(std::make_integer_sequence<unsigned, 17>{});
    d3d[1] = &com_addref; d3d[2] = &com_release; d3d[16] = &d3d9_create_device; d3d[4]=&d3d9_adapter_count;
    d3d[5]=&adapter_identifier;d3d[6]=&adapter_modes;d3d[7]=&adapter_enum;d3d[8]=&adapter_current;
    d3d[9]=&check_type;d3d[10]=&check_format;d3d[11]=&check_samples;d3d[12]=&check_depth;d3d[13]=&check_conversion;d3d[14]=&adapter_caps;
    auto dev = traps<1>(std::make_integer_sequence<unsigned, 119>{});
    dev[1] = &com_addref; dev[2] = &com_release; dev[17] = &dev_present; dev[7]=&device_caps;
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
}  // namespace cars::hle
