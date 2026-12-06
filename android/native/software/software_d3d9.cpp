#include "software_d3d9.hpp"
#include "dxvk_d3d9.hpp"
#include <d3d9.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <new>
#include <stdexcept>
#include <vector>

namespace cars::software {
namespace {
constexpr HRESULT invalid = static_cast<HRESULT>(std::int32_t{-1});
constexpr DWORD vertex_format = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;
thread_local Present present_frame = nullptr;
thread_local void* present_context = nullptr;

// Advertise only implemented features of this diagnostic software backend.
D3DCAPS9 software_caps(){
    D3DCAPS9 c{};
    c.DeviceType=D3DDEVTYPE_HAL;
    c.AdapterOrdinal=0;
    c.NumberOfAdaptersInGroup=1;
    c.NumSimultaneousRTs=1;
    c.MaxPrimitiveCount=1;
    c.MaxVertexIndex=2;
    return c;
}

struct Vertex { float x, y, z, rhw; std::uint32_t color; };
static_assert(sizeof(Vertex) == 20);

float edge(const Vertex& a, const Vertex& b, float x, float y) {
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

struct Surface final : IDirect3DSurface9 {
    ULONG refs = 1;
    UINT width, height;
    std::vector<std::uint32_t> pixels;
    Surface(UINT w, UINT h) : width(w), height(h), pixels(w * h) {}
    HRESULT QueryInterface(const void*, void**) override { return invalid; }
    ULONG AddRef() override { return ++refs; }
    ULONG Release() override { const auto n = --refs; if (!n) delete this; return n; }
    HRESULT GetDesc(D3DSURFACE_DESC* desc) override {
        *desc = {D3DFMT_X8R8G8B8, width, height};
        return S_OK;
    }
    HRESULT LockRect(D3DLOCKED_RECT* rect, const RECT*, DWORD) override {
        *rect = {int(width * sizeof(std::uint32_t)), pixels.data()};
        return S_OK;
    }
    HRESULT UnlockRect() override { return S_OK; }
};

struct Device final : IDirect3DDevice9 {
    ULONG refs = 1;
    Surface* back;
    bool scene = false;
    DWORD fvf = 0;

    Device(UINT width, UINT height) : back(new Surface(width, height)) {}
    ~Device() { back->Release(); }
    HRESULT QueryInterface(const void*, void**) override { return invalid; }
    ULONG AddRef() override { return ++refs; }
    ULONG Release() override { const auto n = --refs; if (!n) delete this; return n; }

    HRESULT GetDeviceCaps(D3DCAPS9* out) override {
        if(!out)return D3DERR_INVALIDCALL;
        *out=software_caps();return S_OK;
    }
    HRESULT Clear(DWORD count, const D3DRECT*, DWORD flags, D3DCOLOR color, float, DWORD) override {
        if (count || flags != D3DCLEAR_TARGET) return invalid;
        std::fill(back->pixels.begin(), back->pixels.end(), color);
        return S_OK;
    }
    HRESULT BeginScene() override {
        if (scene) return invalid;
        scene = true;
        return S_OK;
    }
    HRESULT EndScene() override {
        if (!scene) return invalid;
        scene = false;
        return S_OK;
    }
    HRESULT SetFVF(DWORD format) override {
        if (format != vertex_format) return invalid;
        fvf = format;
        return S_OK;
    }

    HRESULT DrawPrimitiveUP(unsigned type, UINT count, const void* data, UINT stride) override {
        if (!scene || fvf != vertex_format || type != D3DPT_TRIANGLELIST ||
            count != 1 || !data || stride != sizeof(Vertex)) return invalid;
        std::array<Vertex, 3> vertices;
        std::memcpy(vertices.data(), data, sizeof(vertices));
        if (!std::all_of(vertices.begin(), vertices.end(), [&](const Vertex& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && v.color == vertices[0].color;
        })) return invalid;

        const auto& [a, b, c] = vertices;
        const float area = edge(a, b, c.x, c.y);
        if (!std::isfinite(area) || area == 0) return invalid;
        const float sign = area > 0 ? 1.0f : -1.0f;
        const float limit_x = float(back->width);
        const float limit_y = float(back->height);
        const auto x0 = unsigned(std::clamp(std::min({a.x, b.x, c.x}), 0.0f, limit_x));
        const auto y0 = unsigned(std::clamp(std::min({a.y, b.y, c.y}), 0.0f, limit_y));
        const auto x1 = unsigned(std::clamp(std::ceil(std::max({a.x, b.x, c.x})), 0.0f, limit_x));
        const auto y1 = unsigned(std::clamp(std::ceil(std::max({a.y, b.y, c.y})), 0.0f, limit_y));
        for (unsigned y = y0; y < y1; ++y) {
            for (unsigned x = x0; x < x1; ++x) {
                const float px = float(x) + 0.5f;
                const float py = float(y) + 0.5f;
                if (edge(a, b, px, py) * sign >= 0 && edge(b, c, px, py) * sign >= 0 &&
                    edge(c, a, px, py) * sign >= 0)
                    back->pixels[y * back->width + x] = a.color;
            }
        }
        return S_OK;
    }

    HRESULT Present(const RECT* src, const RECT* dst, HWND, const void*) override {
        if (src || dst || scene || !present_frame) return invalid;
        return present_frame(back->pixels.data(), back->width, back->height, present_context)
            ? S_OK : invalid;
    }
    HRESULT GetBackBuffer(UINT chain, UINT index, D3DBACKBUFFER_TYPE type, IDirect3DSurface9** out) override {
        if (chain || index || type != D3DBACKBUFFER_TYPE_MONO) return invalid;
        back->AddRef();
        *out = back;
        return S_OK;
    }
    HRESULT GetRenderTargetData(IDirect3DSurface9* src, IDirect3DSurface9* dst) override {
        auto* from = static_cast<Surface*>(src);
        auto* to = static_cast<Surface*>(dst);
        if (from->width != to->width || from->height != to->height) return invalid;
        to->pixels = from->pixels;
        return S_OK;
    }
    HRESULT CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool,
                                        IDirect3DSurface9** out, void*) override {
        if (!width || !height || width > 2048 || height > 2048 ||
            format != D3DFMT_X8R8G8B8 || pool != D3DPOOL_SYSTEMMEM) return invalid;
        *out = new Surface(width, height);
        return S_OK;
    }
};

struct Factory final : IDirect3D9 {
    ULONG refs = 1;
    HRESULT QueryInterface(const void*, void**) override { return invalid; }
    ULONG AddRef() override { return ++refs; }
    ULONG Release() override { const auto n = --refs; if (!n) delete this; return n; }
    UINT GetAdapterCount() override { return 1; } // one actual software adapter
    HRESULT GetAdapterIdentifier(UINT adapter,DWORD flags,D3DADAPTER_IDENTIFIER9* out) override {
        if(adapter||!out||(flags&~2u))return D3DERR_INVALIDCALL;
        *out={};
        std::strcpy(out->Driver,"cars-software");
        std::strcpy(out->Description,"Cars diagnostic software rasterizer");
        std::strcpy(out->DeviceName,"CarsSoftware0");
        // Software adapter: no physical GPU PCI IDs or WHQL certification.
        return S_OK;
    }
    // Logical display modes of the software surface, not Android GPU modes.
    static constexpr D3DDISPLAYMODE modes[]={{640,480,60,D3DFMT_X8R8G8B8},{800,600,60,D3DFMT_X8R8G8B8},{1024,768,60,D3DFMT_X8R8G8B8},{1280,720,60,D3DFMT_X8R8G8B8}};
    UINT GetAdapterModeCount(UINT adapter,D3DFORMAT format) override {
        return !adapter&&format==D3DFMT_X8R8G8B8?sizeof(modes)/sizeof(modes[0]):0;
    }
    HRESULT EnumAdapterModes(UINT adapter,D3DFORMAT format,UINT index,D3DDISPLAYMODE* out) override {
        if(!out||index>=GetAdapterModeCount(adapter,format))return D3DERR_INVALIDCALL;
        *out=modes[index];return S_OK;
    }
    HRESULT GetAdapterDisplayMode(UINT adapter,D3DDISPLAYMODE* out) override {
        if(adapter||!out)return D3DERR_INVALIDCALL;
        *out=modes[0];return S_OK;
    }
    HRESULT CheckDeviceType(UINT adapter,D3DDEVTYPE type,D3DFORMAT display,D3DFORMAT back,BOOL windowed) override {
        if(adapter)return D3DERR_INVALIDCALL;
        return type==D3DDEVTYPE_HAL&&display==D3DFMT_X8R8G8B8&&(back==display||(windowed&&back==D3DFMT_UNKNOWN))?S_OK:D3DERR_NOTAVAILABLE;
    }
    HRESULT CheckDeviceFormat(UINT adapter,D3DDEVTYPE type,D3DFORMAT display,DWORD usage,D3DRESOURCETYPE resource,D3DFORMAT check) override {
        if(adapter)return D3DERR_INVALIDCALL;
        // Only plain XRGB surfaces are actually implemented.
        return type==D3DDEVTYPE_HAL&&display==D3DFMT_X8R8G8B8&&resource==D3DRTYPE_SURFACE&&check==display&&usage==0?S_OK:D3DERR_NOTAVAILABLE;
    }
    HRESULT CheckDeviceMultiSampleType(UINT adapter,D3DDEVTYPE type,D3DFORMAT format,BOOL windowed,D3DMULTISAMPLE_TYPE sample,DWORD* levels) override {
        if(adapter)return D3DERR_INVALIDCALL;
        if(type!=D3DDEVTYPE_HAL||format!=D3DFMT_X8R8G8B8||sample!=D3DMULTISAMPLE_NONE)return D3DERR_NOTAVAILABLE;
        if(levels)*levels=1;return S_OK;
    }
    HRESULT CheckDepthStencilMatch(UINT adapter,D3DDEVTYPE,D3DFORMAT,D3DFORMAT,D3DFORMAT) override {
        return adapter?D3DERR_INVALIDCALL:D3DERR_NOTAVAILABLE;
    }
    HRESULT CheckDeviceFormatConversion(UINT adapter,D3DDEVTYPE type,D3DFORMAT src,D3DFORMAT dst) override {
        if(adapter)return D3DERR_INVALIDCALL;
        // StretchRect/format conversion is not implemented.
        (void)type;(void)src;(void)dst;return D3DERR_NOTAVAILABLE;
    }
    HRESULT GetDeviceCaps(UINT adapter,D3DDEVTYPE type,D3DCAPS9* out) override {
        if(adapter||!out)return D3DERR_INVALIDCALL;
        if(type!=D3DDEVTYPE_HAL)return D3DERR_NOTAVAILABLE;
        *out=software_caps();return S_OK;
    }
    HRESULT CreateDevice(UINT adapter, D3DDEVTYPE type, HWND, DWORD,
                         D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) override {
        auto reject=[](const char* reason,HRESULT hr){
            std::fprintf(stderr,"[SOFTWARE D3D9] CreateDevice rejected: %s\n",reason);return hr;
        };
        if(!out)return reject("null output",D3DERR_INVALIDCALL);
        *out=nullptr;
        if(!pp||adapter)return reject("invalid parameters or adapter",D3DERR_INVALIDCALL);
        if(type!=D3DDEVTYPE_HAL)return reject("device type",D3DERR_NOTAVAILABLE);
        if(pp->EnableAutoDepthStencil)return reject("automatic depth/stencil is not implemented",D3DERR_NOTAVAILABLE);
        if(pp->Windowed&&pp->BackBufferFormat==D3DFMT_UNKNOWN)pp->BackBufferFormat=D3DFMT_X8R8G8B8;
        if(pp->BackBufferFormat!=D3DFMT_X8R8G8B8)return reject("backbuffer format",D3DERR_NOTAVAILABLE);
        if(pp->MultiSampleType!=D3DMULTISAMPLE_NONE||pp->MultiSampleQuality)return reject("multisampling",D3DERR_NOTAVAILABLE);
        if(pp->SwapEffect!=D3DSWAPEFFECT_DISCARD||pp->BackBufferCount>1)return reject("swap effect or backbuffer count",D3DERR_NOTAVAILABLE);
        if(!pp->BackBufferWidth||!pp->BackBufferHeight||pp->BackBufferWidth>2048||pp->BackBufferHeight>2048)
            return reject("backbuffer dimensions",D3DERR_INVALIDCALL);
        // Android owns the surface. Fullscreen is a logical guest mode; the
        // identical XRGB buffer is presented to that surface without a host mode switch.
        if(!pp->Windowed){
            bool supported=false;
            for(const auto& mode:modes)if(mode.Width==pp->BackBufferWidth&&mode.Height==pp->BackBufferHeight&&(!pp->FullScreen_RefreshRateInHz||mode.RefreshRate==pp->FullScreen_RefreshRateInHz))supported=true;
            if(!supported)return reject("fullscreen display mode",D3DERR_NOTAVAILABLE);
        }
        try{*out=new Device(pp->BackBufferWidth,pp->BackBufferHeight);}
        catch(const std::bad_alloc&){return reject("out of memory",static_cast<HRESULT>(0x8007000eu));}
        pp->BackBufferCount=1;
        std::fprintf(stderr,"[SOFTWARE D3D9] Created logical %s XRGB backbuffer %ux%u\n",pp->Windowed?"windowed":"fullscreen",pp->BackBufferWidth,pp->BackBufferHeight);
        return S_OK;
    }
};
}

void set_present(Present present, void* context) {
    present_frame = present;
    present_context = context;
}
}

namespace cars::graphics {
// Implementação local desta interface para reaproveitar o runner PE32.
struct DxvkD3d9::Impl {};
DxvkD3d9::DxvkD3d9(const char*) : impl_(std::make_unique<Impl>()) {}
DxvkD3d9::~DxvkD3d9() = default;

IDirect3D9* DxvkD3d9::create_instance(unsigned sdk) const {
    return sdk == D3D_SDK_VERSION ? new software::Factory : nullptr;
}
}
