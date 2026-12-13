#include "frame_profile.hpp"
#include "hle.hpp"
#include "query_pacing.hpp"
#include "missing_collector.hpp"
#include <d3d9.h>
#include <array>
#include <bit>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <future>
#include <thread>
#include <stdexcept>
#include <utility>
#include <vector>

namespace cars::hle {
#ifdef __ANDROID__
static thread_local QueryPacing query_pacing;
#endif
// One native call in flight, never a queue of frames. Only the active
// guest touches Runtime. The worker sees copied arguments and the native
// device, whose Release is serialized with other guest graphics calls.
class PresentWorker {
    std::mutex mutex;
    std::condition_variable cv;
    std::packaged_task<HRESULT()> job;
    bool closing=false;
    std::thread worker;
    void loop() {
        for (;;) {
            std::packaged_task<HRESULT()> next;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock,[&]{return closing || job.valid();});
                if (closing) return;
                next=std::move(job);
            }
            next();
        }
    }
public:
    PresentWorker():worker([this]{loop();}) {}
    ~PresentWorker() {
        { std::lock_guard lock(mutex); closing=true; }
        cv.notify_one();
        worker.join();
    }
    template<class Present>
    HRESULT run(Runtime& r, X86Context& c, Present present) {
        std::packaged_task<HRESULT()> call(std::move(present));
        auto result=call.get_future();
        { std::lock_guard lock(mutex); job=std::move(call); }
        cv.notify_one();
        r.presenting=true;
        try {
            // Fast calls avoid a guest context switch. For slow calls park
            // only this guest, preserving the original synchronous HRESULT.
            if(result.wait_for(std::chrono::milliseconds(1))!=std::future_status::ready)
                do { r.sleep_thread(c,1); }
                while(result.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready);
        } catch (...) {
            result.wait();
            r.presenting=false;
            throw;
        }
        r.presenting=false;
        return result.get();
    }
};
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
    while(r.presenting) r.sleep_thread(c,1);
    const bool at_thunk=c.eip_atual>=0x7f000000u&&c.eip_atual<r.thunk;
    if(r.unicorn_execution||at_thunk){
        // Unicorn and the portable AOT dispatcher stop at the registered thunk.
        // The saved x86 return address
        // must belong to an executable section of the original image.
        if(c.eip_atual<0x7f000000u||c.eip_atual>=r.thunk||((c.eip_atual-0x7f000000u)&15)||
           !cars_lookup(c,c.eip_atual)||!r.mapped||!r.mapped(c.esp,4))
            throw std::runtime_error(std::string("HLE ")+name+": invalid guest thunk/stack");
        const auto caller=cars_load32(r.base,c.esp);
        bool executable=false;
        for(const auto& region:r.code_regions)if(caller>=region.first&&caller<region.end){executable=true;break;}
        if(!executable)throw std::runtime_error(std::string("HLE ")+name+": invalid executable return address 0x"+hx(caller));
        if(r.trace){
            auto count=++r.d3d_trace_counts[name];
            if(count<=8||!(count&(count-1))||std::getenv("CARS_TRACE_FULL"))
                std::fprintf(stderr,"[D3D9] %s count=%llu thunk=0x%s return=0x%s\n",name,static_cast<unsigned long long>(count),hx(c.eip_atual).c_str(),hx(caller).c_str());
        }
        return;
    }
    if (r.text_end && (c.eip_atual < r.text_begin || c.eip_atual >= r.text_end))
        throw std::runtime_error(std::string("HLE ") + name + " chamado fora do .text recompilado, eip=0x" + hx(c.eip_atual));
    if (r.trace) {
        const auto count=++r.d3d_trace_counts[name];
        if(count<=8||!(count&(count-1))||std::getenv("CARS_TRACE_FULL"))
            std::fprintf(stderr,"[D3D9] %s count=%llu call-site=0x%s esp=0x%s\n",name,
                static_cast<unsigned long long>(count),hx(c.eip_atual).c_str(),hx(c.esp).c_str());
    }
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
                      kind == ComObject::VertexBuffer ? r.vtbl_vb :
                      kind == ComObject::IndexBuffer ? r.vtbl_ib : r.vtbl_extra.at(static_cast<unsigned>(kind)-4));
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

// The native resource retains contents between locks. Never lend a shadow
// to another resource until Unlock or the final guest Release.
auto& shadow_pool(const ComObject& obj) {
    return obj.kind == ComObject::VertexBuffer || obj.kind == ComObject::IndexBuffer
        ? rt().free_buffer_shadows : rt().free_rect_shadows;
}

bool acquire_shadow(ComObject& resource, u32 bytes) {
    auto& runtime = rt();
    auto& pool = shadow_pool(resource);
    auto available = pool.lower_bound(bytes);
    if (available != pool.end()) {
        resource.shadow = available->second;
        resource.shadow_capacity = available->first;
        pool.erase(available);
        return true;
    }
    if (runtime.heap > runtime.heap_end || bytes > 0xfffffffcu) return false;
    const u32 remaining = runtime.heap_end - runtime.heap;
    u32 padded = (bytes + 3u) & ~3u;
    if (padded > remaining) return false;
    // A series of slightly larger meshes should not consume a new range each time.
    if ((resource.kind == ComObject::VertexBuffer || resource.kind == ComObject::IndexBuffer) &&
        padded <= 1024 * 1024 && std::bit_ceil(padded) <= remaining)
        padded = std::bit_ceil(padded);
    resource.shadow = runtime.heap;
    resource.shadow_capacity = padded;
    runtime.heap += padded;
    return true;
}

void release_shadow(ComObject& resource) {
    if (!resource.shadow_capacity) return;
    shadow_pool(resource).emplace(resource.shadow_capacity, resource.shadow);
    resource.shadow = 0;
    resource.shadow_capacity = 0;
}

// ---- IUnknown
void com_addref(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IUnknown::AddRef");
    auto it = rt().com.find(arg(c, b, 0));
    if (it == rt().com.end()) throw std::runtime_error("AddRef em objeto desconhecido");
    ++it->second.guest_refs;
    ret(c, b, static_cast<IUnknown*>(it->second.real)->AddRef(), 1);
}
void com_release(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IUnknown::Release");
    const u32 g = arg(c, b, 0);
    auto it = rt().com.find(g);
    if (it == rt().com.end()) throw std::runtime_error("Release em objeto desconhecido");
    if(it->second.guest_refs==1&&it->second.locked_native){
        if(it->second.kind==ComObject::VertexBuffer)static_cast<IDirect3DVertexBuffer9*>(it->second.real)->Unlock();
        else if(it->second.kind==ComObject::IndexBuffer)static_cast<IDirect3DIndexBuffer9*>(it->second.real)->Unlock();
        else if(it->second.kind==ComObject::Texture)static_cast<IDirect3DTexture9*>(it->second.real)->UnlockRect(it->second.locked_level);
        else if(it->second.kind==ComObject::Surface)static_cast<IDirect3DSurface9*>(it->second.real)->UnlockRect();
    }
    if (it->second.guest_refs == 1) release_shadow(it->second);
    const ULONG n = static_cast<IUnknown*>(it->second.real)->Release();
    if (--it->second.guest_refs == 0) { cars_store32(b, g, 0); rt().com.erase(it); }     // vtbl zerada: uso após Release vira trap, não UB silencioso
    ret(c, b, static_cast<u32>(n), 1);
}

// ---- Direct3DCreate9(UINT)  [stdcall, 1 arg]
void hle_Direct3DCreate9(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "d3d9!Direct3DCreate9");
    void* real = rt().create_d3d9 ? rt().create_d3d9(arg(c, b, 0)) : nullptr;
    ret(c, b, real ? make_object(ComObject::D3D9, real) : 0, 1);
}

void d3d9_adapter_count(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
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
void adapter_identifier(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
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
// DXVK Android offers downscaled modes as well as the launcher surface.
// Expose the selected mode alone only if it actually exists for this format.
// Otherwise leave the driver's mode list intact.
#ifdef __ANDROID__
static bool surface_mode(IDirect3D9* f,u32 adapter,D3DFORMAT format,u32 count,D3DDISPLAYMODE& selected){
    D3DDISPLAYMODE current{};
    if(!count||count>128||FAILED(f->GetAdapterDisplayMode(adapter,&current))||
       current.Width<640||current.Height<480||current.Format!=format)return false;
    for(u32 i=count;i>0;--i){
        D3DDISPLAYMODE m{};
        if(SUCCEEDED(f->EnumAdapterModes(adapter,format,i-1,&m))&&
           m.Width==current.Width&&m.Height==current.Height&&m.Format==format){
            selected=m;
            return true;
        }
    }
    return false;
}
#endif
void adapter_modes(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    auto* f=factory(c,b,"IDirect3D9::GetAdapterModeCount");
    const auto adapter=arg(c,b,1);
    const auto format=fmt(c,b,2);
    auto count=f->GetAdapterModeCount(adapter,format);
#ifdef __ANDROID__
    D3DDISPLAYMODE mode{};
    if(surface_mode(f,adapter,format,count,mode)){
        std::fprintf(stderr,"[D3D9] launcher mode=%ux%u available=%u\n",mode.Width,mode.Height,count);
        count=1;
    }
#endif
    ret(c,b,count,3);
}
void adapter_display(X86Context& c,std::uint8_t* b,bool enumerate){
    auto* f=factory(c,b,enumerate?"IDirect3D9::EnumAdapterModes":"IDirect3D9::GetAdapterDisplayMode");
    const unsigned argc=enumerate?5:3;
    const auto out=arg(c,b,argc-1);
    if(!output_ok(out,16))return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),argc);
    D3DDISPLAYMODE m{};
#ifdef __ANDROID__
    if(enumerate){
        const auto adapter=arg(c,b,1);
        const auto format=fmt(c,b,2);
        if(surface_mode(f,adapter,format,f->GetAdapterModeCount(adapter,format),m)){
            if(arg(c,b,3)!=0)return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),argc);
            const u32 words[]={m.Width,m.Height,m.RefreshRate,static_cast<u32>(m.Format)};
            write_guest(b,out,words,sizeof(words));
            return ret(c,b,0,argc);
        }
    }
#endif
    const auto hr=enumerate?f->EnumAdapterModes(arg(c,b,1),fmt(c,b,2),arg(c,b,3),&m):f->GetAdapterDisplayMode(arg(c,b,1),&m);
    if(SUCCEEDED(hr)){
        const u32 words[]={m.Width,m.Height,m.RefreshRate,static_cast<u32>(m.Format)};
        write_guest(b,out,words,sizeof(words));
        if(rt().trace)std::fprintf(stderr,"[D3D9] mode %ux%u refresh=%u format=%u\n",words[0],words[1],words[2],words[3]);
    }
    ret(c,b,static_cast<u32>(hr),argc);
}
void adapter_enum(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);adapter_display(c,b,true);}
void adapter_current(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);adapter_display(c,b,false);}
void check_type(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    auto* f=factory(c,b,"IDirect3D9::CheckDeviceType");
    ret(c,b,static_cast<u32>(f->CheckDeviceType(arg(c,b,1),dtype(c,b),fmt(c,b,3),fmt(c,b,4),arg(c,b,5)!=0)),6);
}
void check_format(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    auto* f=factory(c,b,"IDirect3D9::CheckDeviceFormat");
    ret(c,b,static_cast<u32>(f->CheckDeviceFormat(arg(c,b,1),dtype(c,b),fmt(c,b,3),arg(c,b,4),static_cast<D3DRESOURCETYPE>(arg(c,b,5)),fmt(c,b,6))),7);
}
void check_samples(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    auto* f=factory(c,b,"IDirect3D9::CheckDeviceMultiSampleType");
    const auto out=arg(c,b,6);
    if(out&&!output_ok(out,4))return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),7);
    DWORD levels=0;
    const auto hr=f->CheckDeviceMultiSampleType(arg(c,b,1),dtype(c,b),fmt(c,b,3),arg(c,b,4)!=0,static_cast<D3DMULTISAMPLE_TYPE>(arg(c,b,5)),out?&levels:nullptr);
    if(out&&SUCCEEDED(hr))cars_store32(b,out,levels);
    ret(c,b,static_cast<u32>(hr),7);
}
void check_depth(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    auto* f=factory(c,b,"IDirect3D9::CheckDepthStencilMatch");
    ret(c,b,static_cast<u32>(f->CheckDepthStencilMatch(arg(c,b,1),dtype(c,b),fmt(c,b,3),fmt(c,b,4),fmt(c,b,5))),6);
}
void check_conversion(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    auto* f=factory(c,b,"IDirect3D9::CheckDeviceFormatConversion");
    ret(c,b,static_cast<u32>(f->CheckDeviceFormatConversion(arg(c,b,1),dtype(c,b),fmt(c,b,3),fmt(c,b,4))),5);
}

// D3DCAPS9 has only 32-bit scalar fields and nested 32-bit scalar structs.
static_assert(sizeof(D3DCAPS9)==304, "D3DCAPS9 PE32 ABI");
static_assert(offsetof(D3DCAPS9,MaxPrimitiveCount)==180 && offsetof(D3DCAPS9,MaxStreams)==188);
void adapter_caps(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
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
void device_caps(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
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
void d3d9_create_device(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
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
        const auto handle=make_object(ComObject::Device, dev);
        constexpr DWORD multithreaded=0x4; // D3DCREATE_MULTITHREADED
        rt().com.at(handle).multithreaded_device=(flags & multithreaded)!=0;
        cars_store32(b, out_g, handle);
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

void dev_begin_scene(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IDirect3DDevice9::BeginScene");
    ret(c, b, static_cast<u32>(static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real)->BeginScene()), 1);
}
void dev_end_scene(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IDirect3DDevice9::EndScene");
    ret(c, b, static_cast<u32>(static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real)->EndScene()), 1);
}
// ---- Clear(this, Count, pRects, Flags, Color, Z, Stencil)  [7 dwords]; Z é um float de 32 bits em um dword da pilha
void dev_clear(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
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
    if(r.window)if(const auto stop=r.window->stop_reason())throw GuestExit{stop};
    using Clock = std::chrono::steady_clock;
    const auto before = Clock::now();
    const auto window=static_cast<HWND>(native_hwnd(wnd_g));
    const auto present=[=] {
        return dev->Present(src_g ? &s : nullptr, dst_g ? &d : nullptr, window, nullptr);
    };
    const bool cooperative=r.aot_cooperative && r.sleep_thread && !r.verify &&
        object(arg(c,b,0),ComObject::Device).multithreaded_device && !std::getenv("CARS_SYNC_PRESENT");
    if(cooperative && !r.present_worker) r.present_worker=std::make_shared<PresentWorker>();
    cars::perf::Scope timedPresent(cars::perf::Present);
    const HRESULT hr=cooperative ? r.present_worker->run(r,c,present) : present();
#if defined(__ANDROID__)
    // Includes scheduler time while waiting for Present, not GPU execution time.
    static thread_local auto start=before;
    static thread_local long long total=0,peak=0,frames=0;
    const auto done=Clock::now();
    const long long us=std::chrono::duration_cast<std::chrono::microseconds>(done-before).count();
    total+=us;peak=std::max(peak,us);++frames;
    if(done-start>=std::chrono::seconds(5)){
        const auto elapsed=std::chrono::duration<double,std::milli>(done-start).count();
        std::fprintf(stderr,"[PERF] frames=%lld frame_avg_ms=%.2f present_avg_ms=%.2f present_peak_ms=%.2f\n",
                     frames,elapsed/frames,total/(1000.0*frames),peak/1000.0);
        if(query_pacing.polls){
            std::fprintf(stderr,"[GPU-WAIT] polls=%u pending_flush=%u yields=%u\n",
                query_pacing.polls,query_pacing.pending,query_pacing.yields);
            query_pacing={};
        }
        start=done;frames=total=peak=0;
    }
#endif
    if (r.trace) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-before).count();
        if (ms >= 100) std::fprintf(stderr,"[SLOW-PRESENT] frame=%u ms=%lld hr=0x%08X\n",
                                   r.presents, static_cast<long long>(ms), static_cast<u32>(hr));
    }
    if (FAILED(hr)) throw std::runtime_error("Present falhou: HRESULT 0x" + hx(static_cast<u32>(hr)));
    ++r.presents;
    cars::perf::profile.present=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-before).count();
    cars::perf::profile.frame(r.presents);
    if(r.measure_thunks){std::lock_guard lock(r.thunk_mutex);++r.thunk_frame;}
    if (r.window) {
        r.window->presented();
        r.window->pump();
    }
    ret(c, b, static_cast<u32>(hr), 5);
    // Yield only the guest renderer, not the entire host executor, so the
    // asset-loading guest thread can continue while the renderer is paced.
    if(r.window&&r.sleep_thread&&!r.verify){
        const auto interval=r.window->frame_interval_ms();
        if(interval)r.sleep_thread(c,interval);
    }
}

// O PoC usa exclusivamente vértices pré-transformados com cor difusa.
constexpr DWORD triangle_fvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;
struct TriangleVertex {
    float x, y, z, rhw;
    u32 color;
};
static_assert(sizeof(TriangleVertex) == 20);

void dev_set_fvf(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IDirect3DDevice9::SetFVF");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const auto fvf = arg(c, b, 1);
#ifndef CARS_REAL_D3D9
    if (fvf != triangle_fvf) throw std::runtime_error("SetFVF: formato fora do PoC");
#endif
    ret(c, b, static_cast<u32>(dev->SetFVF(fvf)), 2);
}

void dev_draw_primitive_up(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IDirect3DDevice9::DrawPrimitiveUP");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const auto vertices_va = arg(c, b, 3);
#ifdef CARS_REAL_D3D9
    const auto type=static_cast<D3DPRIMITIVETYPE>(arg(c,b,1));
    const u32 count=arg(c,b,2),stride=arg(c,b,4);
    std::uint64_t vertices=0;
    switch(type){
        case D3DPT_POINTLIST: vertices=count;break;
        case D3DPT_LINELIST: vertices=std::uint64_t(count)*2;break;
        case D3DPT_LINESTRIP: vertices=std::uint64_t(count)+1;break;
        case D3DPT_TRIANGLELIST: vertices=std::uint64_t(count)*3;break;
        case D3DPT_TRIANGLESTRIP:case D3DPT_TRIANGLEFAN: vertices=std::uint64_t(count)+2;break;
        default:return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),5);
    }
    if(!count)vertices=0;
    // DXVK consumes the vertex data synchronously. Validate the complete
    // guest span before exposing it, with overflow-safe arithmetic.
    if(!stride||!vertices_va||vertices>0xffffffffull/stride)
        return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),5);
    const auto size=vertices*stride;
    if(std::uint64_t(vertices_va)+size>0x100000000ull||
       (rt().mapped&&!rt().mapped(vertices_va,static_cast<std::size_t>(size?size:1))))
        return ret(c,b,static_cast<u32>(D3DERR_INVALIDCALL),5);
    const auto hr=dev->DrawPrimitiveUP(type,count,b+vertices_va,stride);
#else
    if (arg(c, b, 1) != D3DPT_TRIANGLELIST || arg(c, b, 2) != 1 ||
        !vertices_va || arg(c, b, 4) != sizeof(TriangleVertex))
        throw std::runtime_error("DrawPrimitiveUP: esperado um triângulo XYZRHW com cor");
    std::array<TriangleVertex, 3> vertices{};
    read_guest(b, vertices_va, vertices.data(), sizeof(vertices));
    const auto hr = dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, vertices.data(), sizeof(TriangleVertex));
#endif
    ret(c, b, static_cast<u32>(hr), 5);
}

constexpr u32 invalid_call = static_cast<u32>(D3DERR_INVALIDCALL);

bool can_allocate_buffer(Runtime& r, u32 length) {
    if (!length || r.heap > r.heap_end || r.heap_end - r.heap < 8) return false;
    if (r.free_buffer_shadows.lower_bound(length) != r.free_buffer_shadows.end()) return true;
    return ((std::uint64_t{length} + 3u) & ~std::uint64_t{3}) <= r.heap_end - r.heap - 8;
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
    cars_store32(r.base, out, guest);
}

void dev_create_vertex_buffer(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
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
void buffer_lock(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Lock);
    enter(c, Kind == ComObject::IndexBuffer ? "IDirect3DIndexBuffer9::Lock" : "IDirect3DVertexBuffer9::Lock");
    auto& vb = object(arg(c, b, 0), Kind);
    const u32 offset = arg(c, b, 1), requested = arg(c, b, 2);
    const u32 out = arg(c, b, 3), flags = arg(c, b, 4);
    constexpr u32 modes = D3DLOCK_DISCARD | D3DLOCK_NOOVERWRITE;
    // D3DLOCK_NOSYSLOCK=0x800, D3DLOCK_READONLY=0x10,
    // D3DLOCK_DONOTWAIT=0x4000, D3DLOCK_NO_DIRTY_UPDATE=0x8000.
    constexpr u32 allowed = modes | 0x800u | 0x10u | 0x4000u | 0x8000u;
    const bool valid_out=out&&(!rt().mapped||rt().mapped(out,4));
    auto finish=[&](u32 hr,const char* reason,u32 ptr=0){
        if(valid_out)cars_store32(b,out,ptr);
        if(hr||(rt().trace&&(rt().d3d_trace_counts[Kind==ComObject::IndexBuffer?"IDirect3DIndexBuffer9::Lock":"IDirect3DVertexBuffer9::Lock"]<=8||std::getenv("CARS_TRACE_FULL"))))std::fprintf(stderr,"[D3D9] BufferLock %s object=0x%08x offset=%u requested=%u total=%u usage=0x%x flags=0x%x out=0x%08x guest=0x%08x hr=0x%08x\n",
            reason,arg(c,b,0),offset,requested,vb.size,vb.usage,flags,out,ptr,hr);
        ret(c,b,hr,5);
    };
    if(!valid_out||vb.locked_native||offset>=vb.size||requested>vb.size-offset||
        (flags&~allowed)||(flags&modes)==modes||
        ((flags&modes)&&!(vb.usage&D3DUSAGE_DYNAMIC))||
        ((flags&0x10u)&&((flags&modes)||(vb.usage&8u))))
        return finish(invalid_call,"invalid request");
    const auto size=requested?requested:vb.size-offset;
    if (!acquire_shadow(vb, vb.size))
        return finish(E_OUTOFMEMORY, "buffer shadow exhausted");
    const auto ptr = vb.shadow + offset;
    if (rt().mapped && !rt().mapped(ptr, size)) {
        release_shadow(vb);
        return finish(invalid_call, "shadow unavailable");
    }
    void* native=nullptr;HRESULT hr;
    if constexpr(Kind==ComObject::IndexBuffer)hr=static_cast<IDirect3DIndexBuffer9*>(vb.real)->Lock(offset,size,&native,flags);
    else hr=static_cast<IDirect3DVertexBuffer9*>(vb.real)->Lock(offset,size,&native,flags);
    if (FAILED(hr)) {
        release_shadow(vb);
        return finish(static_cast<u32>(hr), "native rejected");
    }
    if(!native){
        if constexpr(Kind==ComObject::IndexBuffer)static_cast<IDirect3DIndexBuffer9*>(vb.real)->Unlock();
        else static_cast<IDirect3DVertexBuffer9*>(vb.real)->Unlock();
        release_shadow(vb);
        return finish(invalid_call,"native returned null");
    }
    vb.lock_started=std::chrono::steady_clock::now();
    vb.locked_native=native;vb.lock_offset=offset;vb.lock_size=size;vb.lock_flags=flags;
    // Preserve existing bytes on readable locks, never read a discarded range
    // or a buffer created with D3DUSAGE_WRITEONLY.
    if((flags&D3DLOCK_DISCARD)||(vb.usage&8u))std::memset(b+ptr,0,size);
    else std::memcpy(b+ptr,native,size);
    finish(D3D_OK,"native accepted",ptr);
}
template<ComObject::Kind Kind, class Native>
void buffer_unlock(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Lock);
    enter(c, Kind == ComObject::IndexBuffer ? "IDirect3DIndexBuffer9::Unlock" : "IDirect3DVertexBuffer9::Unlock");
    auto& vb=object(arg(c,b,0),Kind);
    if(!vb.locked_native||!vb.lock_size)return ret(c,b,invalid_call,1);
    if(!(vb.lock_flags&0x10u))std::memcpy(vb.locked_native,b+vb.shadow+vb.lock_offset,vb.lock_size);
    HRESULT hr=static_cast<Native*>(vb.real)->Unlock();
    vb.locked_native=nullptr;vb.lock_size=0;
    release_shadow(vb);
    if(FAILED(hr)||(rt().trace&&(rt().d3d_trace_counts[Kind==ComObject::IndexBuffer?"IDirect3DIndexBuffer9::Unlock":"IDirect3DVertexBuffer9::Unlock"]<=8||std::getenv("CARS_TRACE_FULL"))))std::fprintf(stderr,"[D3D9] BufferUnlock hr=0x%08x\n",static_cast<u32>(hr));
    ret(c,b,static_cast<u32>(hr),1);
}

void dev_create_index_buffer(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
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

void dev_set_indices(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IDirect3DDevice9::SetIndices");
    auto& device = object(arg(c, b, 0), ComObject::Device);
    auto* dev = static_cast<IDirect3DDevice9*>(device.real);
    const u32 handle = arg(c, b, 1);
    auto* buffer = handle ? static_cast<IDirect3DIndexBuffer9*>(object(handle, ComObject::IndexBuffer).real) : nullptr;
    const HRESULT hr = dev->SetIndices(buffer);
    if (SUCCEEDED(hr)) device.index_buffer = handle;
    ret(c, b, static_cast<u32>(hr), 2);
}

void dev_draw_indexed(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IDirect3DDevice9::DrawIndexedPrimitive");
    auto& device = object(arg(c, b, 0), ComObject::Device);
    auto* dev = static_cast<IDirect3DDevice9*>(device.real);
    const auto type = static_cast<D3DPRIMITIVETYPE>(arg(c, b, 1));
    const u32 start = arg(c, b, 5), primitives = arg(c, b, 6);
    const auto it = rt().com.find(device.index_buffer);
    const auto reject = [&](const char* reason) {
        if (rt().trace) {
            auto n = ++rt().d3d_trace_counts[reason];
            if (n <= 8 || !(n & (n-1)))
                std::fprintf(stderr, "[D3D9] DrawIndexedPrimitive rejected reason=%s type=%u first=%u primitives=%u\n",
                             reason, static_cast<u32>(type), start, primitives);
        }
        ret(c, b, invalid_call, 7);
    };
    if (it == rt().com.end() || it->second.kind != ComObject::IndexBuffer || it->second.lock_size)
        return reject("unavailable-index-buffer");
    // Index buffers admitted by CreateIndexBuffer are UINT16. Widen before
    // arithmetic so a large primitive count cannot wrap past the bounds check.
    const std::uint64_t n = primitives;
    std::uint64_t count;
    switch (type) {
        case D3DPT_LINELIST: count = 2 * n; break;
        case D3DPT_LINESTRIP: count = n + 1; break;
        case D3DPT_TRIANGLELIST: count = 3 * n; break;
        case D3DPT_TRIANGLESTRIP:
        case D3DPT_TRIANGLEFAN: count = n + 2; break;
        default: return reject("invalid-indexed-topology");
    }
    const auto offset = std::uint64_t{start} * 2;
    if (offset + count * 2 > it->second.size)
        return reject("index-range");
    const HRESULT hr = dev->DrawIndexedPrimitive(type,
        static_cast<std::int32_t>(arg(c, b, 2)), arg(c, b, 3), arg(c, b, 4), start, primitives);
    if (rt().trace || (rt().verify_indexed_quad && rt().presents == 0)) {
        const auto draws = rt().d3d_trace_counts["IDirect3DDevice9::DrawIndexedPrimitive"];
        if (rt().verify_indexed_quad || draws <= 8 || !(draws & (draws-1)) || std::getenv("CARS_TRACE_FULL"))
            std::cerr << "[CARS] Índices: buffer=0x" << hx(device.index_buffer) << " offset=" << offset
                      << " tipo=UINT16 count=" << count << " tamanho=" << it->second.size
                      << " topology=" << static_cast<u32>(type) << " hr=0x" << hx(static_cast<u32>(hr)) << '\n';
    }
    ret(c, b, static_cast<u32>(hr), 7);
}

void dev_set_stream_source(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IDirect3DDevice9::SetStreamSource");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const u32 handle = arg(c, b, 2);
    auto* vb = handle ? static_cast<IDirect3DVertexBuffer9*>(object(handle, ComObject::VertexBuffer).real) : nullptr;
    ret(c, b, static_cast<u32>(dev->SetStreamSource(arg(c, b, 1), vb, arg(c, b, 3), arg(c, b, 4))), 5);
}

void dev_draw_primitive(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IDirect3DDevice9::DrawPrimitive");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    const auto type = static_cast<D3DPRIMITIVETYPE>(arg(c, b, 1));
    ret(c, b, static_cast<u32>(dev->DrawPrimitive(type, arg(c, b, 2), arg(c, b, 3))), 4);
}

void dev_set_render_state(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    enter(c, "IDirect3DDevice9::SetRenderState");
    auto* dev = static_cast<IDirect3DDevice9*>(object(arg(c, b, 0), ComObject::Device).real);
    ret(c, b, static_cast<u32>(dev->SetRenderState(
        static_cast<D3DRENDERSTATETYPE>(arg(c, b, 1)), arg(c, b, 2))), 3);
}


// D3D9 guest ABI. Only fixed-layout PODs cross directly by value;
// host pointers and COM references always remain in the runtime.
bool gfx_range(u32 p,std::size_t n){return p&&std::uint64_t(p)+n<=0x100000000ull&&(!rt().mapped||rt().mapped(p,n));}
IDirect3DDevice9* gfx_device(X86Context& c,std::uint8_t* b){return static_cast<IDirect3DDevice9*>(object(arg(c,b,0),ComObject::Device).real);}
template<class T> T* gfx_obj(u32 g,ComObject::Kind kind){return g?static_cast<T*>(object(g,kind).real):nullptr;}
template<class T> void gfx_return_object(X86Context& c,std::uint8_t* b,u32 out,ComObject::Kind kind,T* obj,HRESULT hr,unsigned argc){
    if(SUCCEEDED(hr)&&obj){
        try{cars_store32(b,out,make_object(kind,obj));}catch(...){obj->Release();throw;}
    }else if(SUCCEEDED(hr))hr=D3DERR_INVALIDCALL;
    ret(c,b,static_cast<u32>(hr),argc);
}
#define GFX_BEGIN(name) enter(c,"IDirect3DDevice9::" #name);auto* d=gfx_device(c,b)
#define GFX_RET(expr,n) ret(c,b,static_cast<u32>(expr),n)
#define GFX_A(i) arg(c,b,i)
#define GFX_NEW(name,T,kind,outidx,n,expr) void gfx_##name(X86Context& c,std::uint8_t* b){GFX_BEGIN(name);const auto out=GFX_A(outidx);if(!gfx_range(out,4))return GFX_RET(D3DERR_INVALIDCALL,n);cars_store32(b,out,0);T* obj=nullptr;auto hr=expr;gfx_return_object(c,b,out,ComObject::kind,obj,hr,n);}
GFX_NEW(GetBackBuffer,IDirect3DSurface9,Surface,4,5,d->GetBackBuffer(GFX_A(1),GFX_A(2),static_cast<D3DBACKBUFFER_TYPE>(GFX_A(3)),&obj))
#ifdef CARS_REAL_D3D9
#define GFX_SIMPLE(name,expr,n) void gfx_##name(X86Context& c,std::uint8_t* b){GFX_BEGIN(name);GFX_RET(expr,n);}
GFX_SIMPLE(TestCooperativeLevel,d->TestCooperativeLevel(),1)
GFX_SIMPLE(GetAvailableTextureMem,d->GetAvailableTextureMem(),1)
GFX_SIMPLE(EvictManagedResources,d->EvictManagedResources(),1)
GFX_SIMPLE(SetSamplerState,d->SetSamplerState(GFX_A(1),static_cast<D3DSAMPLERSTATETYPE>(GFX_A(2)),GFX_A(3)),4)
GFX_SIMPLE(SetTextureStageState,d->SetTextureStageState(GFX_A(1),static_cast<D3DTEXTURESTAGESTATETYPE>(GFX_A(2)),GFX_A(3)),4)
GFX_SIMPLE(SetSoftwareVertexProcessing,d->SetSoftwareVertexProcessing(GFX_A(1)!=0),2)
GFX_SIMPLE(GetSoftwareVertexProcessing,d->GetSoftwareVertexProcessing(),1)
GFX_SIMPLE(LightEnable,d->LightEnable(GFX_A(1),GFX_A(2)!=0),3)
GFX_SIMPLE(SetTexture,d->SetTexture(GFX_A(1),gfx_obj<IDirect3DTexture9>(GFX_A(2),ComObject::Texture)),3)
GFX_SIMPLE(SetRenderTarget,d->SetRenderTarget(GFX_A(1),gfx_obj<IDirect3DSurface9>(GFX_A(2),ComObject::Surface)),3)
GFX_SIMPLE(SetDepthStencilSurface,d->SetDepthStencilSurface(gfx_obj<IDirect3DSurface9>(GFX_A(1),ComObject::Surface)),2)
GFX_SIMPLE(SetVertexDeclaration,d->SetVertexDeclaration(gfx_obj<IDirect3DVertexDeclaration9>(GFX_A(1),ComObject::VertexDeclaration)),2)
GFX_SIMPLE(SetVertexShader,d->SetVertexShader(gfx_obj<IDirect3DVertexShader9>(GFX_A(1),ComObject::VertexShader)),2)
GFX_SIMPLE(SetPixelShader,d->SetPixelShader(gfx_obj<IDirect3DPixelShader9>(GFX_A(1),ComObject::PixelShader)),2)
GFX_SIMPLE(SetStreamSourceFreq,d->SetStreamSourceFreq(GFX_A(1),GFX_A(2)),3)
GFX_SIMPLE(SetNPatchMode,d->SetNPatchMode(std::bit_cast<float>(GFX_A(1))),2)
GFX_SIMPLE(GetNPatchMode,std::bit_cast<u32>(d->GetNPatchMode()),1)
GFX_SIMPLE(SetDialogBoxMode,d->SetDialogBoxMode(GFX_A(1)!=0),2)
GFX_SIMPLE(GetNumberOfSwapChains,d->GetNumberOfSwapChains(),1)
GFX_SIMPLE(ShowCursor,d->ShowCursor(GFX_A(1)!=0),2)
GFX_SIMPLE(SetCursorProperties,d->SetCursorProperties(GFX_A(1),GFX_A(2),gfx_obj<IDirect3DSurface9>(GFX_A(3),ComObject::Surface)),4)
GFX_SIMPLE(UpdateTexture,d->UpdateTexture(gfx_obj<IDirect3DTexture9>(GFX_A(1),ComObject::Texture),gfx_obj<IDirect3DTexture9>(GFX_A(2),ComObject::Texture)),3)
GFX_SIMPLE(GetRenderTargetData,d->GetRenderTargetData(gfx_obj<IDirect3DSurface9>(GFX_A(1),ComObject::Surface),gfx_obj<IDirect3DSurface9>(GFX_A(2),ComObject::Surface)),3)
GFX_SIMPLE(GetFrontBufferData,d->GetFrontBufferData(GFX_A(1),gfx_obj<IDirect3DSurface9>(GFX_A(2),ComObject::Surface)),3)
static_assert(sizeof(D3DGAMMARAMP)==1536,"D3D9 x86 gamma ramp: 3 arrays of 256 WORDs");
void gfx_SetGammaRamp(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(SetGammaRamp);
    D3DGAMMARAMP ramp{};
    if(!gfx_range(GFX_A(3),sizeof ramp))throw std::runtime_error("SetGammaRamp: invalid guest ramp");
    read_guest(b,GFX_A(3),&ramp,sizeof ramp);
    d->SetGammaRamp(GFX_A(1),GFX_A(2),&ramp);
    // void method: stdcall still consumes this + 3 arguments.
    GFX_RET(0,4);
}
void gfx_GetGammaRamp(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(GetGammaRamp);
    D3DGAMMARAMP ramp{};
    if(!gfx_range(GFX_A(2),sizeof ramp))throw std::runtime_error("GetGammaRamp: invalid guest ramp");
    d->GetGammaRamp(GFX_A(1),&ramp);
    write_guest(b,GFX_A(2),&ramp,sizeof ramp);
    GFX_RET(0,3);
}
void gfx_SetCursorPosition(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(SetCursorPosition);d->SetCursorPosition(static_cast<int>(GFX_A(1)),static_cast<int>(GFX_A(2)),GFX_A(3));GFX_RET(0,4);
}
void gfx_Reset(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(Reset);const auto p=GFX_A(1);
    if(!gfx_range(p,sizeof(GuestPresentParams)))return GFX_RET(D3DERR_INVALIDCALL,2);
    GuestPresentParams g{};read_guest(b,p,&g,sizeof g);D3DPRESENT_PARAMETERS h{};
    h.BackBufferWidth=g.BackBufferWidth;h.BackBufferHeight=g.BackBufferHeight;
    h.BackBufferFormat=static_cast<D3DFORMAT>(g.BackBufferFormat);h.BackBufferCount=g.BackBufferCount;
    h.MultiSampleType=static_cast<D3DMULTISAMPLE_TYPE>(g.MultiSampleType);h.MultiSampleQuality=g.MultiSampleQuality;
    h.SwapEffect=static_cast<D3DSWAPEFFECT>(g.SwapEffect);h.hDeviceWindow=static_cast<HWND>(native_hwnd(g.hDeviceWindow));
    h.Windowed=g.Windowed;h.EnableAutoDepthStencil=g.EnableAutoDepthStencil;h.AutoDepthStencilFormat=static_cast<D3DFORMAT>(g.AutoDepthStencilFormat);
    h.Flags=g.Flags;h.FullScreen_RefreshRateInHz=g.FullScreen_RefreshRateInHz;h.PresentationInterval=g.PresentationInterval;
    if(rt().trace)std::fprintf(stderr,"[D3D9] Reset guest request %ux%u windowed=%u depth=%u fmt=%u hwnd=0x%08X\n",g.BackBufferWidth,g.BackBufferHeight,g.Windowed,g.EnableAutoDepthStencil,g.BackBufferFormat,g.hDeviceWindow);
    auto hr=d->Reset(&h);
    if(SUCCEEDED(hr)){
        g.BackBufferWidth=h.BackBufferWidth;g.BackBufferHeight=h.BackBufferHeight;g.BackBufferFormat=h.BackBufferFormat;g.BackBufferCount=h.BackBufferCount;
        g.MultiSampleType=h.MultiSampleType;g.MultiSampleQuality=h.MultiSampleQuality;g.SwapEffect=h.SwapEffect;g.Windowed=h.Windowed;
        g.EnableAutoDepthStencil=h.EnableAutoDepthStencil;g.AutoDepthStencilFormat=h.AutoDepthStencilFormat;g.Flags=h.Flags;
        g.FullScreen_RefreshRateInHz=h.FullScreen_RefreshRateInHz;g.PresentationInterval=h.PresentationInterval;
        write_guest(b,p,&g,sizeof g);
    }
    std::fprintf(stderr,"[D3D9] Reset hr=0x%08X resolved=%ux%u\n",static_cast<u32>(hr),h.BackBufferWidth,h.BackBufferHeight);
    GFX_RET(hr,2);
}
bool gfx_rect(std::uint8_t* b,u32 p,RECT& out){if(!p)return true;if(!gfx_range(p,sizeof out))return false;read_guest(b,p,&out,sizeof out);return true;}
void gfx_StretchRect(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(StretchRect);RECT src{},dst{};
    if(!gfx_rect(b,GFX_A(2),src)||!gfx_rect(b,GFX_A(4),dst))return GFX_RET(D3DERR_INVALIDCALL,6);
    GFX_RET(d->StretchRect(gfx_obj<IDirect3DSurface9>(GFX_A(1),ComObject::Surface),GFX_A(2)?&src:nullptr,gfx_obj<IDirect3DSurface9>(GFX_A(3),ComObject::Surface),GFX_A(4)?&dst:nullptr,static_cast<D3DTEXTUREFILTERTYPE>(GFX_A(5))),6);
}
void gfx_ColorFill(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(ColorFill);RECT rect{};if(!gfx_rect(b,GFX_A(2),rect))return GFX_RET(D3DERR_INVALIDCALL,4);
    GFX_RET(d->ColorFill(gfx_obj<IDirect3DSurface9>(GFX_A(1),ComObject::Surface),GFX_A(2)?&rect:nullptr,GFX_A(3)),4);
}
void gfx_UpdateSurface(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(UpdateSurface);RECT rect{};POINT point{};
    if(!gfx_rect(b,GFX_A(2),rect)||(GFX_A(4)&&!gfx_range(GFX_A(4),sizeof point)))return GFX_RET(D3DERR_INVALIDCALL,5);
    if(GFX_A(4))read_guest(b,GFX_A(4),&point,sizeof point);
    GFX_RET(d->UpdateSurface(gfx_obj<IDirect3DSurface9>(GFX_A(1),ComObject::Surface),GFX_A(2)?&rect:nullptr,gfx_obj<IDirect3DSurface9>(GFX_A(3),ComObject::Surface),GFX_A(4)?&point:nullptr),5);
}
template<bool Depth>void gfx_create_target(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    enter(c,Depth?"IDirect3DDevice9::CreateDepthStencilSurface":"IDirect3DDevice9::CreateRenderTarget");
    auto* d=gfx_device(c,b);const auto out=GFX_A(7);
    if(!gfx_range(out,4)||GFX_A(8))return GFX_RET(D3DERR_INVALIDCALL,9);
    cars_store32(b,out,0);IDirect3DSurface9* obj=nullptr;HRESULT hr;
    if constexpr(Depth)hr=d->CreateDepthStencilSurface(GFX_A(1),GFX_A(2),static_cast<D3DFORMAT>(GFX_A(3)),static_cast<D3DMULTISAMPLE_TYPE>(GFX_A(4)),GFX_A(5),GFX_A(6)!=0,&obj,nullptr);
    else hr=d->CreateRenderTarget(GFX_A(1),GFX_A(2),static_cast<D3DFORMAT>(GFX_A(3)),static_cast<D3DMULTISAMPLE_TYPE>(GFX_A(4)),GFX_A(5),GFX_A(6)!=0,&obj,nullptr);
    gfx_return_object(c,b,out,ComObject::Surface,obj,hr,9);
}
void gfx_CreateOffscreenPlainSurface(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(CreateOffscreenPlainSurface);const auto out=GFX_A(5);
    if(!gfx_range(out,4)||GFX_A(6))return GFX_RET(D3DERR_INVALIDCALL,7);
    cars_store32(b,out,0);IDirect3DSurface9* obj=nullptr;
    auto hr=d->CreateOffscreenPlainSurface(GFX_A(1),GFX_A(2),static_cast<D3DFORMAT>(GFX_A(3)),static_cast<D3DPOOL>(GFX_A(4)),&obj,nullptr);
    gfx_return_object(c,b,out,ComObject::Surface,obj,hr,7);
}
#define GFX_IN(name,T,idx,n,expr) void gfx_##name(X86Context& c,std::uint8_t* b){GFX_BEGIN(name);T v{};if(!gfx_range(GFX_A(idx),sizeof v))return GFX_RET(D3DERR_INVALIDCALL,n);read_guest(b,GFX_A(idx),&v,sizeof v);GFX_RET(expr,n);}
GFX_IN(SetTransform,D3DMATRIX,2,3,d->SetTransform(static_cast<D3DTRANSFORMSTATETYPE>(GFX_A(1)),&v))
GFX_IN(MultiplyTransform,D3DMATRIX,2,3,d->MultiplyTransform(static_cast<D3DTRANSFORMSTATETYPE>(GFX_A(1)),&v))
GFX_IN(SetViewport,D3DVIEWPORT9,1,2,d->SetViewport(&v))
GFX_IN(SetMaterial,D3DMATERIAL9,1,2,d->SetMaterial(&v))
GFX_IN(SetLight,D3DLIGHT9,2,3,d->SetLight(GFX_A(1),&v))
GFX_IN(SetScissorRect,RECT,1,2,d->SetScissorRect(&v))
GFX_IN(SetClipStatus,D3DCLIPSTATUS9,1,2,d->SetClipStatus(&v))
#define GFX_OUT(name,T,idx,n,expr) void gfx_##name(X86Context& c,std::uint8_t* b){GFX_BEGIN(name);T v{};if(!gfx_range(GFX_A(idx),sizeof v))return GFX_RET(D3DERR_INVALIDCALL,n);auto hr=expr;if(SUCCEEDED(hr))write_guest(b,GFX_A(idx),&v,sizeof v);GFX_RET(hr,n);}
GFX_OUT(GetTransform,D3DMATRIX,2,3,d->GetTransform(static_cast<D3DTRANSFORMSTATETYPE>(GFX_A(1)),&v))
GFX_OUT(GetViewport,D3DVIEWPORT9,1,2,d->GetViewport(&v))
GFX_OUT(GetMaterial,D3DMATERIAL9,1,2,d->GetMaterial(&v))
GFX_OUT(GetLight,D3DLIGHT9,2,3,d->GetLight(GFX_A(1),&v))
GFX_OUT(GetRenderState,DWORD,2,3,d->GetRenderState(static_cast<D3DRENDERSTATETYPE>(GFX_A(1)),&v))
GFX_OUT(GetTextureStageState,DWORD,3,4,d->GetTextureStageState(GFX_A(1),static_cast<D3DTEXTURESTAGESTATETYPE>(GFX_A(2)),&v))
GFX_OUT(GetSamplerState,DWORD,3,4,d->GetSamplerState(GFX_A(1),static_cast<D3DSAMPLERSTATETYPE>(GFX_A(2)),&v))
GFX_OUT(GetScissorRect,RECT,1,2,d->GetScissorRect(&v))
GFX_OUT(GetFVF,DWORD,1,2,d->GetFVF(&v))
GFX_OUT(GetClipStatus,D3DCLIPSTATUS9,1,2,d->GetClipStatus(&v))
GFX_OUT(ValidateDevice,DWORD,1,2,d->ValidateDevice(&v))
GFX_OUT(GetDisplayMode,D3DDISPLAYMODE,2,3,d->GetDisplayMode(GFX_A(1),&v))
GFX_OUT(GetRasterStatus,D3DRASTER_STATUS,2,3,d->GetRasterStatus(GFX_A(1),&v))
GFX_OUT(GetLightEnable,BOOL,2,3,d->GetLightEnable(GFX_A(1),&v))
GFX_OUT(GetStreamSourceFreq,UINT,2,3,d->GetStreamSourceFreq(GFX_A(1),&v))
#define GFX_CONSTANT(name,T,stride) void gfx_##name(X86Context& c,std::uint8_t* b){GFX_BEGIN(name);const auto count=GFX_A(3);if(count>4096||!gfx_range(GFX_A(2),std::size_t(count)*stride*sizeof(T)))return GFX_RET(D3DERR_INVALIDCALL,4);std::vector<T> data(std::size_t(count)*stride);read_guest(b,GFX_A(2),data.data(),data.size()*sizeof(T));GFX_RET(d->name(GFX_A(1),data.data(),count),4);}
GFX_CONSTANT(SetVertexShaderConstantF,float,4)
GFX_CONSTANT(SetVertexShaderConstantI,int,4)
GFX_CONSTANT(SetVertexShaderConstantB,BOOL,1)
GFX_CONSTANT(SetPixelShaderConstantF,float,4)
GFX_CONSTANT(SetPixelShaderConstantI,int,4)
GFX_CONSTANT(SetPixelShaderConstantB,BOOL,1)
// Queries use the actual DXVK object; never manufacture completion or
// occlusion/timestamp data. A null output is the documented support probe.
void gfx_CreateQuery(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(CreateQuery);
    const auto type=static_cast<D3DQUERYTYPE>(GFX_A(1));
    const auto out=GFX_A(2);
    if(out&&!gfx_range(out,4))return GFX_RET(D3DERR_INVALIDCALL,3);
    if(out)cars_store32(b,out,0);
    IDirect3DQuery9* query=nullptr;
    auto hr=d->CreateQuery(type,out?&query:nullptr);
    if(rt().trace||FAILED(hr))std::fprintf(stderr,"[D3D9] CreateQuery type=%u probe=%u hr=0x%08x\n",static_cast<u32>(type),unsigned(!out),static_cast<u32>(hr));
    if(!out)return GFX_RET(hr,3);
    gfx_return_object(c,b,out,ComObject::Query,query,hr,3);
}
IDirect3DQuery9* gfx_query(X86Context& c,std::uint8_t* b){
    return static_cast<IDirect3DQuery9*>(object(GFX_A(0),ComObject::Query).real);
}
void gfx_query_device(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    enter(c,"IDirect3DQuery9::GetDevice");auto* q=gfx_query(c,b);
    auto out=GFX_A(1);if(!gfx_range(out,4))return GFX_RET(D3DERR_INVALIDCALL,2);
    cars_store32(b,out,0);IDirect3DDevice9* dev=nullptr;auto hr=q->GetDevice(&dev);
    gfx_return_object(c,b,out,ComObject::Device,dev,hr,2);
}
void gfx_query_type(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    enter(c,"IDirect3DQuery9::GetType");GFX_RET(gfx_query(c,b)->GetType(),1);
}
void gfx_query_size(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    enter(c,"IDirect3DQuery9::GetDataSize");GFX_RET(gfx_query(c,b)->GetDataSize(),1);
}
void gfx_query_issue(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
#ifdef __ANDROID__
    query_pacing.reset();
#endif
    enter(c,"IDirect3DQuery9::Issue");GFX_RET(gfx_query(c,b)->Issue(GFX_A(1)),2);
}
void gfx_query_data(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    enter(c,"IDirect3DQuery9::GetData");auto* q=gfx_query(c,b);
    const auto out=GFX_A(1),size=GFX_A(2),flags=GFX_A(3);
    if((size&&!gfx_range(out,size))||(!size&&out&&!gfx_range(out,1)))return GFX_RET(D3DERR_INVALIDCALL,4);
    // Passing null/zero is the real status-only query. S_FALSE must remain
    // distinguishable from S_OK; the original game controls polling.
    const HRESULT hr=q->GetData(out?b+out:nullptr,size,flags);
#ifdef __ANDROID__
    auto& r=rt();
    const bool pending=hr==S_FALSE && (flags&D3DGETDATA_FLUSH);
    const bool pause=query_pacing.poll(GFX_A(0),pending);
    // Preserve the driver's actual return value. No guest pointers or
    // query references are used after the cooperative switch.
    ret(c,b,static_cast<u32>(hr),4);
    if(pause&&r.aot_cooperative&&r.sleep_thread&&!r.trace&&!r.verify){
        ++query_pacing.yields;
        r.sleep_thread(c,1);
    }
#else
    GFX_RET(hr,4);
#endif
}
GFX_NEW(GetDirect3D,IDirect3D9,D3D9,1,2,d->GetDirect3D(&obj))
GFX_NEW(GetRenderTarget,IDirect3DSurface9,Surface,2,3,d->GetRenderTarget(GFX_A(1),&obj))
GFX_NEW(GetDepthStencilSurface,IDirect3DSurface9,Surface,1,2,d->GetDepthStencilSurface(&obj))
// Getters may legitimately return a null binding with S_OK. Preserve guest
// COM identity for live objects and consume the native reference from Get*.
template<class T> void gfx_store_binding(std::uint8_t* b,u32 out,ComObject::Kind kind,T* obj){
    if(!obj)return;
    for(auto& [g,o]:rt().com)if(o.kind==kind&&o.real==obj){++o.guest_refs;cars_store32(b,out,g);return;}
    try{cars_store32(b,out,make_object(kind,obj));}catch(...){obj->Release();throw;}
}
void gfx_GetTexture(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(GetTexture);auto out=GFX_A(2);
    if(!gfx_range(out,4))return GFX_RET(D3DERR_INVALIDCALL,3);
    cars_store32(b,out,0);IDirect3DBaseTexture9* obj=nullptr;
    auto hr=d->GetTexture(GFX_A(1),&obj);
    if(SUCCEEDED(hr)&&obj){
        if(obj->GetType()!=D3DRTYPE_TEXTURE){obj->Release();throw std::runtime_error("GetTexture: non-2D texture ABI not implemented");}
        gfx_store_binding(b,out,ComObject::Texture,static_cast<IDirect3DTexture9*>(obj));
    }
    GFX_RET(hr,3);
}
#define GFX_BINDING(name,T,kind) void gfx_##name(X86Context& c,std::uint8_t* b){GFX_BEGIN(name);auto out=GFX_A(1);if(!gfx_range(out,4))return GFX_RET(D3DERR_INVALIDCALL,2);cars_store32(b,out,0);T* obj=nullptr;auto hr=d->name(&obj);if(SUCCEEDED(hr))gfx_store_binding(b,out,ComObject::kind,obj);GFX_RET(hr,2);}
GFX_BINDING(GetVertexDeclaration,IDirect3DVertexDeclaration9,VertexDeclaration)
GFX_BINDING(GetVertexShader,IDirect3DVertexShader9,VertexShader)
GFX_BINDING(GetPixelShader,IDirect3DPixelShader9,PixelShader)
GFX_BINDING(GetIndices,IDirect3DIndexBuffer9,IndexBuffer)
#undef GFX_BINDING
void gfx_GetStreamSource(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(GetStreamSource);auto out=GFX_A(2),offset=GFX_A(3),stride=GFX_A(4);
    if(!gfx_range(out,4)||!gfx_range(offset,4)||!gfx_range(stride,4))return GFX_RET(D3DERR_INVALIDCALL,5);
    cars_store32(b,out,0);IDirect3DVertexBuffer9* obj=nullptr;UINT off=0,step=0;
    auto hr=d->GetStreamSource(GFX_A(1),&obj,&off,&step);
    if(SUCCEEDED(hr)){gfx_store_binding(b,out,ComObject::VertexBuffer,obj);cars_store32(b,offset,off);cars_store32(b,stride,step);}
    GFX_RET(hr,5);
}
void gfx_CreateTexture(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(CreateTexture);const auto out=GFX_A(7);
    if(!gfx_range(out,4)||GFX_A(8))return GFX_RET(D3DERR_INVALIDCALL,9);
    cars_store32(b,out,0);IDirect3DTexture9* obj=nullptr;
    const auto hr=d->CreateTexture(GFX_A(1),GFX_A(2),GFX_A(3),GFX_A(4),static_cast<D3DFORMAT>(GFX_A(5)),static_cast<D3DPOOL>(GFX_A(6)),&obj,nullptr);
    gfx_return_object(c,b,out,ComObject::Texture,obj,hr,9);
}
void gfx_CreateVertexDeclaration(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    GFX_BEGIN(CreateVertexDeclaration);const auto out=GFX_A(2),p=GFX_A(1);
    if(!gfx_range(out,4))return GFX_RET(D3DERR_INVALIDCALL,3);
    cars_store32(b,out,0);std::vector<D3DVERTEXELEMENT9> elements;
    for(unsigned i=0;i<65;++i){D3DVERTEXELEMENT9 e{};const auto pos=std::uint64_t(p)+i*sizeof e;
        if(pos>0xffffffffu||!gfx_range(static_cast<u32>(pos),sizeof e))return GFX_RET(D3DERR_INVALIDCALL,3);
        read_guest(b,static_cast<u32>(pos),&e,sizeof e);elements.push_back(e);
        if(e.Stream==0xff&&e.Type==D3DDECLTYPE_UNUSED)break;
    }
    if(elements.empty()||elements.back().Stream!=0xff||elements.back().Type!=D3DDECLTYPE_UNUSED)return GFX_RET(D3DERR_INVALIDCALL,3);
    IDirect3DVertexDeclaration9* obj=nullptr;auto hr=d->CreateVertexDeclaration(elements.data(),&obj);
    gfx_return_object(c,b,out,ComObject::VertexDeclaration,obj,hr,3);
}
bool gfx_shader(std::uint8_t* b,u32 p,std::vector<DWORD>& tokens,bool pixel){
    // SM2/3 instructions carry their operand length; comment blocks have their
    // own count. Never scan arbitrary guest memory looking for END.
    auto read=[&](DWORD& v){if(!gfx_range(p,4)||p>0xfffffffbu||tokens.size()>=65536)return false;v=cars_load32(b,p);p+=4;tokens.push_back(v);return true;};
    DWORD token=0;if(!read(token)||(token>>16)!=(pixel?0xffffu:0xfffeu)||((token>>8)&0xff)<2||((token>>8)&0xff)>3)return false;
    while(read(token)){
        const auto op=token&0xffffu;if(op==0xffffu)return token==0x0000ffffu;
        const unsigned len=op==0xfffeu?(token>>16)&0x7fffu:(token>>24)&15u;
        for(unsigned i=0;i<len;++i)if(!read(token))return false;
    }
    return false;
}
template<bool Pixel> void gfx_create_shader(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    enter(c,Pixel?"IDirect3DDevice9::CreatePixelShader":"IDirect3DDevice9::CreateVertexShader");
    auto* d=gfx_device(c,b);const auto out=GFX_A(2);
    if(!gfx_range(out,4))return GFX_RET(D3DERR_INVALIDCALL,3);
    cars_store32(b,out,0);std::vector<DWORD> tokens;
    if(!gfx_shader(b,GFX_A(1),tokens,Pixel))return GFX_RET(D3DERR_INVALIDCALL,3);
    if constexpr(Pixel){IDirect3DPixelShader9* obj=nullptr;auto hr=d->CreatePixelShader(tokens.data(),&obj);gfx_return_object(c,b,out,ComObject::PixelShader,obj,hr,3);}
    else{IDirect3DVertexShader9* obj=nullptr;auto hr=d->CreateVertexShader(tokens.data(),&obj);gfx_return_object(c,b,out,ComObject::VertexShader,obj,hr,3);}
}
void gfx_texture_desc(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    enter(c,"IDirect3DTexture9::GetLevelDesc");auto* t=gfx_obj<IDirect3DTexture9>(GFX_A(0),ComObject::Texture);D3DSURFACE_DESC v{};
    if(!gfx_range(GFX_A(2),sizeof v))return GFX_RET(D3DERR_INVALIDCALL,3);auto hr=t->GetLevelDesc(GFX_A(1),&v);if(SUCCEEDED(hr))write_guest(b,GFX_A(2),&v,sizeof v);GFX_RET(hr,3);
}
void gfx_texture_surface(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    enter(c,"IDirect3DTexture9::GetSurfaceLevel");auto* t=gfx_obj<IDirect3DTexture9>(GFX_A(0),ComObject::Texture);const auto out=GFX_A(2);
    if(!gfx_range(out,4))return GFX_RET(D3DERR_INVALIDCALL,3);cars_store32(b,out,0);IDirect3DSurface9* obj=nullptr;auto hr=t->GetSurfaceLevel(GFX_A(1),&obj);gfx_return_object(c,b,out,ComObject::Surface,obj,hr,3);
}
// IDirect3DResource9 and IDirect3DBaseTexture9 methods use the native object.
template<class T,ComObject::Kind Kind> void gfx_resource_type(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DResource9::GetType");GFX_RET(gfx_obj<T>(GFX_A(0),Kind)->GetType(),1);}
template<class T,ComObject::Kind Kind> void gfx_resource_set_priority(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DResource9::SetPriority");GFX_RET(gfx_obj<T>(GFX_A(0),Kind)->SetPriority(GFX_A(1)),2);}
template<class T,ComObject::Kind Kind> void gfx_resource_get_priority(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DResource9::GetPriority");GFX_RET(gfx_obj<T>(GFX_A(0),Kind)->GetPriority(),1);}
template<class T,ComObject::Kind Kind> void gfx_resource_preload(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DResource9::PreLoad");gfx_obj<T>(GFX_A(0),Kind)->PreLoad();GFX_RET(0,1);}
void gfx_texture_set_lod(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DBaseTexture9::SetLOD");GFX_RET(gfx_obj<IDirect3DTexture9>(GFX_A(0),ComObject::Texture)->SetLOD(GFX_A(1)),2);}
void gfx_texture_get_lod(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DBaseTexture9::GetLOD");GFX_RET(gfx_obj<IDirect3DTexture9>(GFX_A(0),ComObject::Texture)->GetLOD(),1);}
void gfx_texture_set_filter(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DBaseTexture9::SetAutoGenFilterType");GFX_RET(gfx_obj<IDirect3DTexture9>(GFX_A(0),ComObject::Texture)->SetAutoGenFilterType(static_cast<D3DTEXTUREFILTERTYPE>(GFX_A(1))),2);}
void gfx_texture_get_filter(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DBaseTexture9::GetAutoGenFilterType");GFX_RET(gfx_obj<IDirect3DTexture9>(GFX_A(0),ComObject::Texture)->GetAutoGenFilterType(),1);}
void gfx_texture_levels(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DTexture9::GetLevelCount");GFX_RET(gfx_obj<IDirect3DTexture9>(GFX_A(0),ComObject::Texture)->GetLevelCount(),1);}
void gfx_texture_mips(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);enter(c,"IDirect3DTexture9::GenerateMipSubLevels");gfx_obj<IDirect3DTexture9>(GFX_A(0),ComObject::Texture)->GenerateMipSubLevels();GFX_RET(0,1);}
void gfx_surface_desc(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Draw);
    enter(c,"IDirect3DSurface9::GetDesc");auto* t=gfx_obj<IDirect3DSurface9>(GFX_A(0),ComObject::Surface);D3DSURFACE_DESC v{};
    if(!gfx_range(GFX_A(1),sizeof v))return GFX_RET(D3DERR_INVALIDCALL,2);auto hr=t->GetDesc(&v);if(SUCCEEDED(hr))write_guest(b,GFX_A(1),&v,sizeof v);GFX_RET(hr,2);
}
#endif
// Full-level locks: copy between host DXVK memory and a bounded guest shadow.
// Rectangular locks and unknown compressed layouts are rejected explicitly.
template<bool Texture> void gfx_lock_rect(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Lock);
    constexpr unsigned n=Texture?5:4;
    enter(c,Texture?"IDirect3DTexture9::LockRect":"IDirect3DSurface9::LockRect");
    auto& o=object(GFX_A(0),Texture?ComObject::Texture:ComObject::Surface);
    const u32 level=Texture?GFX_A(1):0,out=GFX_A(Texture?2:1),rect=GFX_A(Texture?3:2),flags=GFX_A(Texture?4:3);
    D3DSURFACE_DESC desc{};
    D3DLOCKED_RECT lock{};
    bool have_desc = false;
    auto fail = [&](HRESULT hr, const char* reason) {
        std::array<unsigned, ComObject::Query + 1> live{};
        unsigned active_locks = 0;
        const auto now = std::chrono::steady_clock::now();
        auto oldest = now;
        for (const auto& entry : rt().com) {
            const auto& resource = entry.second;
            ++live[resource.kind];
            if (resource.locked_native) {
                ++active_locks;
                oldest = std::min(oldest, resource.lock_started);
            }
        }
        const auto oldest_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - oldest).count();
        std::fprintf(stderr,
            "[D3D9] LockRect kind=%s object=0x%08x level=%u rect=0x%08x flags=0x%x "
            "hr=0x%08x reason=%s desc_valid=%u pool=%u usage=0x%x pitch=%d "
            "nested=%u active_locks=%u oldest_lock_ms=%lld guest_heap_free=%u "
            "live_textures=%u live_surfaces=%u live_vb=%u live_ib=%u\n",
            Texture ? "texture" : "surface", GFX_A(0), level, rect, flags,
            static_cast<u32>(hr), reason, unsigned(have_desc), static_cast<u32>(desc.Pool),
            static_cast<u32>(desc.Usage), lock.Pitch, unsigned(o.locked_native != nullptr),
            active_locks, static_cast<long long>(oldest_ms), rt().heap_end - rt().heap,
            live[ComObject::Texture], live[ComObject::Surface],
            live[ComObject::VertexBuffer], live[ComObject::IndexBuffer]);
        GFX_RET(hr,n);
    };
    if(!gfx_range(out,8))return fail(D3DERR_INVALIDCALL,"invalid-output");
    // Some retail callers keep using D3DLOCKED_RECT even when LockRect fails.
    // Never leave the previous descriptor fields as a stale pitch/pointer: a
    // null result turns that guest bug into a bounded access violation instead
    // of silently copying texture bytes over an unrelated guest allocation.
    cars_store32(b,out,0);cars_store32(b,out+4,0);
    if(o.locked_native||rect)return fail(D3DERR_INVALIDCALL,o.locked_native?"nested-lock":"unsupported-rectangle");
    HRESULT hr;
    auto unlock=[&](){if constexpr(Texture)return static_cast<IDirect3DTexture9*>(o.real)->UnlockRect(level);else return static_cast<IDirect3DSurface9*>(o.real)->UnlockRect();};
    if constexpr(Texture){auto* t=static_cast<IDirect3DTexture9*>(o.real);hr=t->GetLevelDesc(level,&desc);have_desc=SUCCEEDED(hr);if(have_desc)hr=t->LockRect(level,&lock,nullptr,flags);}
    else{auto* t=static_cast<IDirect3DSurface9*>(o.real);hr=t->GetDesc(&desc);have_desc=SUCCEEDED(hr);if(have_desc)hr=t->LockRect(&lock,nullptr,flags);}
    if(FAILED(hr))return fail(hr,have_desc?"native-lock":"native-description");
    auto rows=desc.Height;
    const auto fmt=static_cast<u32>(desc.Format);
    // DXT1..5 are block compressed. Other FOURCCs need a dedicated layout.
    if(fmt==0x31545844u||fmt==0x32545844u||fmt==0x33545844u||fmt==0x34545844u||fmt==0x35545844u)rows=(rows+3)/4;
    else if(fmt>255){unlock();return fail(D3DERR_NOTAVAILABLE,"unsupported-format");}
    const auto bytes=std::uint64_t(lock.Pitch>0?lock.Pitch:0)*rows;
    if(!lock.pBits||!bytes||bytes>8u*1024u*1024u){unlock();return fail(D3DERR_INVALIDCALL,"invalid-native-layout");}
    if (!acquire_shadow(o, static_cast<u32>(bytes))) {
        unlock();
        return fail(E_OUTOFMEMORY, "guest-shadow-heap");
    }
    o.lock_started=std::chrono::steady_clock::now();
    o.locked_native=lock.pBits;o.locked_pitch=static_cast<u32>(lock.Pitch);o.locked_level=level;o.lock_size=static_cast<u32>(bytes);o.lock_flags=flags;
    if(flags&D3DLOCK_DISCARD)std::memset(b+o.shadow,0,o.lock_size);else std::memcpy(b+o.shadow,lock.pBits,o.lock_size);
    cars_store32(b,out,o.locked_pitch);cars_store32(b,out+4,o.shadow);GFX_RET(S_OK,n);
}
template<bool Texture> void gfx_unlock_rect(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Lock);
    constexpr unsigned n=Texture?2:1;enter(c,Texture?"IDirect3DTexture9::UnlockRect":"IDirect3DSurface9::UnlockRect");
    auto& o=object(GFX_A(0),Texture?ComObject::Texture:ComObject::Surface);
    if(!o.locked_native||(Texture&&GFX_A(1)!=o.locked_level))return GFX_RET(D3DERR_INVALIDCALL,n);
    if(!(o.lock_flags&D3DLOCK_READONLY))std::memcpy(o.locked_native,b+o.shadow,o.lock_size);
    HRESULT hr;if constexpr(Texture)hr=static_cast<IDirect3DTexture9*>(o.real)->UnlockRect(o.locked_level);else hr=static_cast<IDirect3DSurface9*>(o.real)->UnlockRect();
    o.locked_native = nullptr;
    o.lock_size = 0;
    release_shadow(o);
    GFX_RET(hr,n);
}
#undef GFX_BEGIN
#undef GFX_RET
#undef GFX_A
#undef GFX_SIMPLE
#undef GFX_IN
#undef GFX_OUT
#undef GFX_CONSTANT
#undef GFX_NEW

// ---- slots sem implementação: trap explícito, nunca sucesso silencioso
template <unsigned Iface, unsigned Slot> void unimplemented(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Draw);
    if (rt().missing_collector) {
        // Known HRESULT-only setters can be skipped without synthesizing objects
        // or leaving output pointers uninitialized. Includes the COM this word.
        constexpr unsigned words = Iface == 1 && (Slot == 55 || Slot == 71) ? 3 :
                                   Iface == 1 && Slot == 73 ? 2 : 0;
        rt().missing_collector->record("com=" + std::to_string(Iface) + "/" + std::to_string(Slot),
            "bytes=- size=0 eip=" + hx(c.eip_atual) +
            (words ? " action=return-s-ok" : " action=stop-no-fallback"));
        if constexpr (words) {
            ret(c, b, S_OK, words);
            return;
        }
    }
    throw std::runtime_error(std::string(Iface == 9 ? "IDirect3DQuery9" : Iface == 8 ? "IDirect3DPixelShader9" : Iface == 7 ? "IDirect3DVertexShader9" : Iface == 6 ? "IDirect3DVertexDeclaration9" : Iface == 5 ? "IDirect3DSurface9" : Iface == 4 ? "IDirect3DTexture9" : Iface == 3 ? "IDirect3DIndexBuffer9" : Iface == 2 ? "IDirect3DVertexBuffer9" : Iface == 1 ? "IDirect3DDevice9" : "IDirect3D9") + " slot " + std::to_string(Slot) + " não implementado (eip=0x" + hx(c.eip_atual) + ")");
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
    dev[18]=gfx_GetBackBuffer;
#ifdef CARS_REAL_D3D9
    dev[3]=gfx_TestCooperativeLevel;
    dev[4]=gfx_GetAvailableTextureMem;
    dev[5]=gfx_EvictManagedResources;
    dev[8]=gfx_GetDisplayMode;
    dev[6]=gfx_GetDirect3D;
    dev[10]=gfx_SetCursorProperties;dev[11]=gfx_SetCursorPosition;dev[12]=gfx_ShowCursor;
    dev[15]=gfx_GetNumberOfSwapChains;dev[16]=gfx_Reset;dev[19]=gfx_GetRasterStatus;
    dev[20]=gfx_SetDialogBoxMode;dev[21]=gfx_SetGammaRamp;dev[22]=gfx_GetGammaRamp;
    dev[28]=gfx_create_target<false>;dev[29]=gfx_create_target<true>;
    dev[30]=gfx_UpdateSurface;dev[31]=gfx_UpdateTexture;dev[32]=gfx_GetRenderTargetData;
    dev[33]=gfx_GetFrontBufferData;dev[34]=gfx_StretchRect;dev[35]=gfx_ColorFill;dev[36]=gfx_CreateOffscreenPlainSurface;
    dev[54]=gfx_GetLightEnable;dev[103]=gfx_GetStreamSourceFreq;
    dev[23]=gfx_CreateTexture;
    dev[37]=gfx_SetRenderTarget;
    dev[38]=gfx_GetRenderTarget;
    dev[39]=gfx_SetDepthStencilSurface;
    dev[40]=gfx_GetDepthStencilSurface;
    dev[44]=gfx_SetTransform;
    dev[45]=gfx_GetTransform;
    dev[46]=gfx_MultiplyTransform;
    dev[47]=gfx_SetViewport;
    dev[48]=gfx_GetViewport;
    dev[49]=gfx_SetMaterial;
    dev[50]=gfx_GetMaterial;
    dev[51]=gfx_SetLight;
    dev[52]=gfx_GetLight;
    dev[53]=gfx_LightEnable;
    dev[58]=gfx_GetRenderState;
    dev[62]=gfx_SetClipStatus;
    dev[63]=gfx_GetClipStatus;
    dev[64]=gfx_GetTexture;dev[65]=gfx_SetTexture;
    dev[66]=gfx_GetTextureStageState;
    dev[67]=gfx_SetTextureStageState;
    dev[68]=gfx_GetSamplerState;
    dev[69]=gfx_SetSamplerState;
    dev[70]=gfx_ValidateDevice;
    dev[75]=gfx_SetScissorRect;
    dev[76]=gfx_GetScissorRect;
    dev[77]=gfx_SetSoftwareVertexProcessing;
    dev[78]=gfx_GetSoftwareVertexProcessing;
    dev[79]=gfx_SetNPatchMode;
    dev[80]=gfx_GetNPatchMode;
    dev[86]=gfx_CreateVertexDeclaration;
    dev[87]=gfx_SetVertexDeclaration;dev[88]=gfx_GetVertexDeclaration;
    dev[90]=gfx_GetFVF;
    dev[92]=gfx_SetVertexShader;dev[93]=gfx_GetVertexShader;
    dev[94]=gfx_SetVertexShaderConstantF;
    dev[96]=gfx_SetVertexShaderConstantI;
    dev[98]=gfx_SetVertexShaderConstantB;
    dev[102]=gfx_SetStreamSourceFreq;
    dev[101]=gfx_GetStreamSource;dev[105]=gfx_GetIndices;
    dev[107]=gfx_SetPixelShader;dev[108]=gfx_GetPixelShader;
    dev[109]=gfx_SetPixelShaderConstantF;
    dev[111]=gfx_SetPixelShaderConstantI;
    dev[113]=gfx_SetPixelShaderConstantB;
    dev[91]=gfx_create_shader<false>;dev[106]=gfx_create_shader<true>;
    dev[118]=gfx_CreateQuery;
#endif
    auto surface=traps<5>(std::make_integer_sequence<unsigned,17>{});
    surface[1]=com_addref;surface[2]=com_release;
    surface[13]=gfx_lock_rect<false>;surface[14]=gfx_unlock_rect<false>;
#ifdef CARS_REAL_D3D9
    auto texture=traps<4>(std::make_integer_sequence<unsigned,22>{});
    texture[1]=com_addref;texture[2]=com_release;
    texture[7]=gfx_resource_set_priority<IDirect3DTexture9,ComObject::Texture>;
    texture[8]=gfx_resource_get_priority<IDirect3DTexture9,ComObject::Texture>;
    texture[9]=gfx_resource_preload<IDirect3DTexture9,ComObject::Texture>;
    texture[10]=gfx_resource_type<IDirect3DTexture9,ComObject::Texture>;
    texture[11]=gfx_texture_set_lod;texture[12]=gfx_texture_get_lod;
    texture[13]=gfx_texture_levels;texture[14]=gfx_texture_set_filter;texture[15]=gfx_texture_get_filter;texture[16]=gfx_texture_mips;
    texture[17]=gfx_texture_desc;texture[18]=gfx_texture_surface;texture[19]=gfx_lock_rect<true>;texture[20]=gfx_unlock_rect<true>;
    surface[7]=gfx_resource_set_priority<IDirect3DSurface9,ComObject::Surface>;
    surface[8]=gfx_resource_get_priority<IDirect3DSurface9,ComObject::Surface>;
    surface[9]=gfx_resource_preload<IDirect3DSurface9,ComObject::Surface>;
    surface[10]=gfx_resource_type<IDirect3DSurface9,ComObject::Surface>;
    surface[12]=gfx_surface_desc;
    auto declaration=traps<6>(std::make_integer_sequence<unsigned,5>{});declaration[1]=com_addref;declaration[2]=com_release;
    auto vs=traps<7>(std::make_integer_sequence<unsigned,5>{});vs[1]=com_addref;vs[2]=com_release;
    auto ps=traps<8>(std::make_integer_sequence<unsigned,5>{});ps[1]=com_addref;ps[2]=com_release;
    auto query=traps<9>(std::make_integer_sequence<unsigned,8>{});
    query[1]=com_addref;query[2]=com_release;query[3]=gfx_query_device;query[4]=gfx_query_type;query[5]=gfx_query_size;query[6]=gfx_query_issue;query[7]=gfx_query_data;
    r.vtbl_extra={alloc_vtable(r,texture),alloc_vtable(r,surface),alloc_vtable(r,declaration),alloc_vtable(r,vs),alloc_vtable(r,ps),alloc_vtable(r,query)};
#else
    r.vtbl_extra[1]=alloc_vtable(r,surface);
#endif
    r.vtbl_ib = alloc_vtable(r, ib);
    r.vtbl_d3d9 = alloc_vtable(r, d3d); r.vtbl_dev = alloc_vtable(r, dev); r.vtbl_vb = alloc_vtable(r, vb);
    imports["d3d9.dll!direct3dcreate9"] = &hle_Direct3DCreate9;
}
void release_all(Runtime& r) {
    for (auto kind : {ComObject::Query, ComObject::Surface, ComObject::Texture, ComObject::VertexDeclaration, ComObject::VertexShader, ComObject::PixelShader, ComObject::IndexBuffer, ComObject::VertexBuffer, ComObject::Device, ComObject::D3D9})
        for (auto it = r.com.begin(); it != r.com.end();) {
            if (it->second.kind != kind) { ++it; continue; }
            if(it->second.locked_native){
                if(kind==ComObject::VertexBuffer)static_cast<IDirect3DVertexBuffer9*>(it->second.real)->Unlock();
                else if(kind==ComObject::IndexBuffer)static_cast<IDirect3DIndexBuffer9*>(it->second.real)->Unlock();
                else if(kind==ComObject::Texture)static_cast<IDirect3DTexture9*>(it->second.real)->UnlockRect(it->second.locked_level);
                else if(kind==ComObject::Surface)static_cast<IDirect3DSurface9*>(it->second.real)->UnlockRect();
            }
            for (unsigned ref = 0; ref < it->second.guest_refs; ++ref)
                static_cast<IUnknown*>(it->second.real)->Release();
            it = r.com.erase(it);
        }
    if (g_rt == &r) g_rt = nullptr;
}
}  // namespace cars::hle
