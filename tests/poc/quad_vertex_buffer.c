#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define Direct3DCreate9 DfdSdkDirect3DCreate9
#define Direct3DCreate9Ex DfdSdkDirect3DCreate9Ex
#include <d3d9.h>
#undef Direct3DCreate9
#undef Direct3DCreate9Ex
__declspec(dllimport) IDirect3D9* WINAPI Direct3DCreate9(UINT sdk);
__declspec(dllimport) HRESULT WINAPI Direct3DCreate9Ex(UINT sdk, IDirect3D9Ex** out);

typedef HRESULT (STDMETHODCALLTYPE *ClearWords)(
    IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, DWORD, DWORD);

#define FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)
#define GREEN 0xFF00FF00u

/* Bits IEEE 754 de x, y, z e rhw. Duas faces de um quad 64 x 64. */
#define V(x, y) x, y, 0u, 0x3F800000u, GREEN
static const DWORD vertices[] = {
    V(0x42800000u, 0x42800000u), V(0x43000000u, 0x42800000u), V(0x42800000u, 0x43000000u),
    V(0x42800000u, 0x43000000u), V(0x43000000u, 0x42800000u), V(0x43000000u, 0x43000000u)
};
#undef V

static D3DPRESENT_PARAMETERS params;
static IDirect3DDevice9* device;
static IDirect3DVertexBuffer9* buffer;
static void* shadow;

#define CHECK(call, code) if (FAILED(call)) ExitProcess(code)

void __cdecl entrada(void) {
    IDirect3D9* d3d;
    HWND window;
    volatile DWORD* guest_vertices;
    DWORD i, color;

    window = CreateWindowExA(0, "STATIC", "DFDRecomp - Quad com vertex buffer",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL, NULL, NULL);
    if (!window) ExitProcess(1);
#ifdef DFD_TEST_D3D9EX
    IDirect3D9Ex* factory_ex;
    IDirect3DDevice9Ex* device_ex;
    CHECK(Direct3DCreate9Ex(D3D_SDK_VERSION, &factory_ex), 2);
    d3d = (IDirect3D9*)factory_ex;
#else
    d3d = Direct3DCreate9(D3D_SDK_VERSION);
#endif
    if (!d3d) ExitProcess(2);

    params.BackBufferWidth = 640;
    params.BackBufferHeight = 480;
    params.BackBufferFormat = D3DFMT_X8R8G8B8;
    params.BackBufferCount = 1;
    params.SwapEffect = D3DSWAPEFFECT_DISCARD;
    params.hDeviceWindow = window;
    params.Windowed = TRUE;

#ifdef DFD_TEST_D3D9EX
    CHECK(IDirect3D9Ex_CreateDeviceEx(factory_ex, 0, D3DDEVTYPE_HAL, window,
        D3DCREATE_SOFTWARE_VERTEXPROCESSING, &params, NULL, &device_ex), 3);
    device = (IDirect3DDevice9*)device_ex;
#else
    CHECK(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, window,
        D3DCREATE_SOFTWARE_VERTEXPROCESSING, &params, &device), 3);
#endif
    CHECK(IDirect3DDevice9_CreateVertexBuffer(device, sizeof(vertices),
        D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, FVF, D3DPOOL_DEFAULT, &buffer, NULL), 4);
    CHECK(IDirect3DVertexBuffer9_Lock(buffer, 0, 0, &shadow, D3DLOCK_DISCARD), 5);
    guest_vertices = (volatile DWORD*)shadow;
    for (i = 0; i < sizeof(vertices) / sizeof(vertices[0]); ++i) guest_vertices[i] = vertices[i];
    CHECK(IDirect3DVertexBuffer9_Unlock(buffer), 6);
    CHECK(IDirect3DDevice9_SetFVF(device, FVF), 7);
    CHECK(IDirect3DDevice9_SetStreamSource(device, 0, buffer, 0, 20), 8);
    CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE), 9);
    CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_LIGHTING, FALSE), 10);

    color = 0xFF0000FFu;
    for (i = 0; i < 90; ++i) {
        /* No ABI x86, o Z float ocupa um dword na pilha. Passa os bits de 0.0f. */
        CHECK(((ClearWords)device->lpVtbl->Clear)(device, 0, NULL, D3DCLEAR_TARGET, color, 0, 0), 11);
        color += 0x1FFFEu;
        CHECK(IDirect3DDevice9_BeginScene(device), 12);
        CHECK(IDirect3DDevice9_DrawPrimitive(device, D3DPT_TRIANGLELIST, 0, 2), 13);
        CHECK(IDirect3DDevice9_EndScene(device), 14);
#ifdef DFD_TEST_D3D9EX
        CHECK(IDirect3DDevice9Ex_PresentEx(device_ex, NULL, NULL, NULL, NULL, 0), 15);
#else
        CHECK(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL), 15);
#endif
        Sleep(16);
    }
    IDirect3DDevice9_SetStreamSource(device, 0, NULL, 0, 0);
    IDirect3DVertexBuffer9_Release(buffer);
    IDirect3DDevice9_Release(device);
    IDirect3D9_Release(d3d);
    ExitProcess(0);
}
