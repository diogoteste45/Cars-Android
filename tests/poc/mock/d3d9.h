// MOCK mínimo com a mesma ORDEM de métodos virtuais de d3d9.h (até Clear). Substitui os headers do DXVK Native só no teste de host.
#pragma once
#include <cstdint>
#include <cstddef>
typedef int32_t HRESULT; typedef unsigned UINT; typedef uint32_t DWORD; typedef uint32_t ULONG; typedef int BOOL; typedef int32_t LONG;
typedef void* HWND; typedef DWORD D3DCOLOR;
#define S_OK 0
#define D3D_OK 0
#define FAILED(h) ((h) < 0)
#define SUCCEEDED(h) ((h) >= 0)
#define D3DERR_NOTAVAILABLE ((HRESULT)0x8876086AL)
#define D3DERR_INVALIDCALL ((HRESULT)0x8876086CL)
#define D3DCLEAR_TARGET 1
#define D3DLOCK_READONLY 0x10
inline constexpr HRESULT E_OUTOFMEMORY = static_cast<HRESULT>(0x8007000Eu);
struct RECT { LONG left, top, right, bottom; };
typedef RECT D3DRECT_;
struct D3DRECT { LONG x1, y1, x2, y2; };
enum D3DFORMAT { D3DFMT_UNKNOWN = 0, D3DFMT_X8R8G8B8 = 22, D3DFMT_INDEX16 = 101 };
struct D3DADAPTER_IDENTIFIER9 {
    char Driver[512], Description[512], DeviceName[32];
    std::int64_t DriverVersion;
    DWORD VendorId, DeviceId, SubSysId, Revision;
    std::uint8_t DeviceIdentifier[16];
    DWORD WHQLLevel;
};
struct D3DDISPLAYMODE { UINT Width, Height, RefreshRate; D3DFORMAT Format; };
enum D3DRESOURCETYPE { D3DRTYPE_SURFACE=1, D3DRTYPE_TEXTURE=3 };
enum D3DMULTISAMPLE_TYPE { D3DMULTISAMPLE_NONE = 0 };
enum D3DSWAPEFFECT { D3DSWAPEFFECT_DISCARD = 1 };
enum D3DDEVTYPE { D3DDEVTYPE_HAL = 1 };
struct D3DCAPS9 {
    D3DDEVTYPE DeviceType; UINT AdapterOrdinal;
    DWORD reserved0[20];
    DWORD MaxTextureWidth, MaxTextureHeight;
    DWORD reserved1[21];
    DWORD MaxPrimitiveCount, MaxVertexIndex, MaxStreams, MaxStreamStride;
    DWORD VertexShaderVersion, MaxVertexShaderConst, PixelShaderVersion;
    DWORD reserved2[6];
    DWORD NumberOfAdaptersInGroup, DeclTypes, NumSimultaneousRTs;
    DWORD reserved3[15];
};
static_assert(sizeof(D3DCAPS9)==304);
enum D3DBACKBUFFER_TYPE { D3DBACKBUFFER_TYPE_MONO = 0 };
enum D3DPOOL { D3DPOOL_DEFAULT = 0, D3DPOOL_SYSTEMMEM = 2 };
struct D3DPRESENT_PARAMETERS {
    UINT BackBufferWidth, BackBufferHeight; D3DFORMAT BackBufferFormat; UINT BackBufferCount;
    D3DMULTISAMPLE_TYPE MultiSampleType; DWORD MultiSampleQuality; D3DSWAPEFFECT SwapEffect; HWND hDeviceWindow;
    BOOL Windowed; BOOL EnableAutoDepthStencil; D3DFORMAT AutoDepthStencilFormat; DWORD Flags;
    UINT FullScreen_RefreshRateInHz; UINT PresentationInterval;
};
struct D3DSURFACE_DESC { D3DFORMAT Format; UINT Width, Height; DWORD Usage; D3DPOOL Pool; };
struct D3DLOCKED_RECT { int Pitch; void* pBits; };
struct IUnknown { virtual HRESULT QueryInterface(const void*, void**) = 0; virtual ULONG AddRef() = 0; virtual ULONG Release() = 0; };
struct IDirect3DTexture9 : IUnknown {
    virtual HRESULT GetLevelDesc(UINT, D3DSURFACE_DESC*) = 0;
    virtual HRESULT LockRect(UINT, D3DLOCKED_RECT*, const RECT*, DWORD) = 0;
    virtual HRESULT UnlockRect(UINT) = 0;
};
struct IDirect3DSurface9 : IUnknown {
    virtual HRESULT GetDesc(D3DSURFACE_DESC*) = 0; virtual HRESULT LockRect(D3DLOCKED_RECT*, const RECT*, DWORD) = 0; virtual HRESULT UnlockRect() = 0;
};
struct IDirect3DDevice9;
using D3DPRIMITIVETYPE = unsigned;
using D3DRENDERSTATETYPE = unsigned;
inline constexpr DWORD D3DUSAGE_DYNAMIC = 0x200, D3DLOCK_NOOVERWRITE = 0x1000, D3DLOCK_DISCARD = 0x2000;
#define P(n) virtual HRESULT p##n() { return -1; }
struct IDirect3DVertexBuffer9 : IUnknown {
    P(3) P(4) P(5) P(6) P(7) P(8) P(9) P(10)
    virtual HRESULT Lock(UINT, UINT, void**, DWORD) = 0;
    virtual HRESULT Unlock() = 0;
};
struct IDirect3DIndexBuffer9 : IUnknown {
    P(3) P(4) P(5) P(6) P(7) P(8) P(9) P(10)
    virtual HRESULT Lock(UINT, UINT, void**, DWORD) = 0;
    virtual HRESULT Unlock() = 0;
};
struct IDirect3D9 : IUnknown {
    P(3) virtual UINT GetAdapterCount() { return 0; }
    virtual HRESULT GetAdapterIdentifier(UINT,DWORD,D3DADAPTER_IDENTIFIER9*) { return D3DERR_INVALIDCALL; }
    virtual UINT GetAdapterModeCount(UINT,D3DFORMAT) { return 0; }
    virtual HRESULT EnumAdapterModes(UINT,D3DFORMAT,UINT,D3DDISPLAYMODE*) { return D3DERR_INVALIDCALL; }
    virtual HRESULT GetAdapterDisplayMode(UINT,D3DDISPLAYMODE*) { return D3DERR_INVALIDCALL; }
    virtual HRESULT CheckDeviceType(UINT,D3DDEVTYPE,D3DFORMAT,D3DFORMAT,BOOL) { return D3DERR_NOTAVAILABLE; }
    virtual HRESULT CheckDeviceFormat(UINT,D3DDEVTYPE,D3DFORMAT,DWORD,D3DRESOURCETYPE,D3DFORMAT) { return D3DERR_NOTAVAILABLE; }
    virtual HRESULT CheckDeviceMultiSampleType(UINT,D3DDEVTYPE,D3DFORMAT,BOOL,D3DMULTISAMPLE_TYPE,DWORD*) { return D3DERR_NOTAVAILABLE; }
    virtual HRESULT CheckDepthStencilMatch(UINT,D3DDEVTYPE,D3DFORMAT,D3DFORMAT,D3DFORMAT) { return D3DERR_NOTAVAILABLE; }
    virtual HRESULT CheckDeviceFormatConversion(UINT,D3DDEVTYPE,D3DFORMAT,D3DFORMAT) { return D3DERR_NOTAVAILABLE; }
    virtual HRESULT GetDeviceCaps(UINT,D3DDEVTYPE,D3DCAPS9*) { return D3DERR_NOTAVAILABLE; } P(15)
    virtual HRESULT CreateDevice(UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**) = 0;
};
struct IDirect3DDevice9 : IUnknown {
    P(3) P(4) P(5) P(6) virtual HRESULT GetDeviceCaps(D3DCAPS9*) { return D3DERR_NOTAVAILABLE; } P(8) P(9) P(10) P(11) P(12) P(13) P(14) P(15) P(16)
    virtual HRESULT Present(const RECT*, const RECT*, HWND, const void*) = 0;                                   // 17
    virtual HRESULT GetBackBuffer(UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9**) = 0;                     // 18
    P(19) P(20) P(21) P(22) P(23) P(24) P(25)
    virtual HRESULT CreateVertexBuffer(UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9**, void*) { return -1; }
    virtual HRESULT CreateIndexBuffer(UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DIndexBuffer9**, void*) { return -1; }
    P(28) P(29) P(30) P(31)
    virtual HRESULT GetRenderTargetData(IDirect3DSurface9*, IDirect3DSurface9*) = 0;                            // 32
    P(33) P(34) P(35)
    virtual HRESULT CreateOffscreenPlainSurface(UINT, UINT, D3DFORMAT, D3DPOOL, IDirect3DSurface9**, void*) = 0; // 36
    P(37) P(38) P(39) P(40)
    virtual HRESULT BeginScene() = 0;                                                                           // 41
    virtual HRESULT EndScene() = 0;                                                                             // 42
    virtual HRESULT Clear(DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD) = 0;                            // 43
    P(44) P(45) P(46) P(47) P(48) P(49) P(50) P(51) P(52) P(53) P(54) P(55) P(56)
    virtual HRESULT SetRenderState(D3DRENDERSTATETYPE, DWORD) { return -1; }
    P(58) P(59) P(60) P(61) P(62) P(63) P(64) P(65) P(66) P(67) P(68) P(69) P(70) P(71) P(72) P(73) P(74) P(75) P(76) P(77) P(78) P(79) P(80)
    virtual HRESULT DrawPrimitive(D3DPRIMITIVETYPE, UINT, UINT) { return -1; }
    virtual HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE, int, UINT, UINT, UINT, UINT) { return -1; }
    virtual HRESULT DrawPrimitiveUP(unsigned, UINT, const void*, UINT) = 0;
    P(84) P(85) P(86) P(87) P(88)
    virtual HRESULT SetFVF(DWORD) = 0;
    P(90) P(91) P(92) P(93) P(94) P(95) P(96) P(97) P(98) P(99)
    virtual HRESULT SetStreamSource(UINT, IDirect3DVertexBuffer9*, UINT, UINT) { return -1; }
    P(101) P(102) P(103)
    virtual HRESULT SetIndices(IDirect3DIndexBuffer9*) { return -1; }
};
#define D3D_SDK_VERSION 32
IDirect3D9* Direct3DCreate9(UINT);

inline constexpr DWORD D3DFVF_XYZRHW = 0x04, D3DFVF_DIFFUSE = 0x40;
inline constexpr unsigned D3DPT_LINELIST = 2, D3DPT_LINESTRIP = 3;
inline constexpr unsigned D3DPT_TRIANGLELIST = 4, D3DPT_TRIANGLESTRIP = 5, D3DPT_TRIANGLEFAN = 6;
