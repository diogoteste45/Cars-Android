#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>

#define FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)
#define GREEN 0xFF00FF00u

/* Bits IEEE 754 de x, y, z e rhw. Duas faces de um quad 64 x 64. */
#define V(x, y) x, y, 0u, 0x3F800000u, GREEN
static const DWORD vertices[] = {
    V(0x42800000u, 0x42800000u), V(0x43000000u, 0x42800000u), V(0x42800000u, 0x43000000u),
    V(0x42800000u, 0x43000000u), V(0x43000000u, 0x42800000u), V(0x43000000u, 0x43000000u)
};
#undef V

/* O argumento float de Clear exige este símbolo no MSVC sem CRT. */
int _fltused = 0x9875;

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
    d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d) ExitProcess(2);

    params.BackBufferWidth = 640;
    params.BackBufferHeight = 480;
    params.BackBufferFormat = D3DFMT_X8R8G8B8;
    params.BackBufferCount = 1;
    params.SwapEffect = D3DSWAPEFFECT_DISCARD;
    params.hDeviceWindow = window;
    params.Windowed = TRUE;

    CHECK(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, window,
        D3DCREATE_SOFTWARE_VERTEXPROCESSING, &params, &device), 3);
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

    for (i = 0; i < 90; ++i) {
        color = 0xFF0000FFu + i * 0x1FFFEu;
        CHECK(IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET, color, 0.0f, 0), 11);
        CHECK(IDirect3DDevice9_BeginScene(device), 12);
        CHECK(IDirect3DDevice9_DrawPrimitive(device, D3DPT_TRIANGLELIST, 0, 2), 13);
        CHECK(IDirect3DDevice9_EndScene(device), 14);
        CHECK(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL), 15);
        Sleep(16);
    }
    IDirect3DDevice9_SetStreamSource(device, 0, NULL, 0, 0);
    IDirect3DVertexBuffer9_Release(buffer);
    IDirect3DDevice9_Release(device);
    IDirect3D9_Release(d3d);
    ExitProcess(0);
}
