#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define Direct3DCreate9 CarsSdkDirect3DCreate9
#include <d3d9.h>
#undef Direct3DCreate9
__declspec(dllimport) IDirect3D9* WINAPI Direct3DCreate9(UINT sdk);

typedef HRESULT (STDMETHODCALLTYPE *ClearWords)(
    IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, DWORD, DWORD);

#define FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)
#define GREEN 0xFF00FF00u

#define CYAN 0xFF00FFFFu
#define MAGENTA 0xFFFF00FFu

/* Quatro vértices por quad e um nono vértice de sentinela. */
#define V(x, y, color) x, y, 0u, 0x3F800000u, color
static const DWORD vertices[] = {
    V(0x42800000u, 0x42800000u, GREEN),
    V(0x43000000u, 0x42800000u, GREEN),
    V(0x42800000u, 0x43000000u, GREEN),
    V(0x43000000u, 0x43000000u, GREEN),
    V(0x43600000u, 0x42800000u, CYAN),
    V(0x43900000u, 0x42800000u, CYAN),
    V(0x43600000u, 0x43000000u, CYAN),
    V(0x43900000u, 0x43000000u, CYAN),
    V(0x43c80000u, 0x43480000u, MAGENTA)
};
#undef V
static const WORD quad_indices[] = {0, 1, 2, 2, 1, 3};

static D3DPRESENT_PARAMETERS params;
static IDirect3DDevice9* device;
static IDirect3DVertexBuffer9* buffer;
static IDirect3DIndexBuffer9* index_a;
static IDirect3DIndexBuffer9* index_b;
static void* shadow;

#define CHECK(call, code) if (FAILED(call)) ExitProcess(code)

void __cdecl entrada(void) {
    IDirect3D9* d3d;
    HWND window;
    volatile DWORD* guest_vertices;
    volatile WORD* guest_indices;
    DWORD i, color;

    window = CreateWindowExA(0, "STATIC", "CarsRecomp - Quad indexado",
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

    CHECK(IDirect3DDevice9_CreateIndexBuffer(device, 128, D3DUSAGE_WRITEONLY,
        D3DFMT_INDEX16, D3DPOOL_DEFAULT, &index_a, NULL), 16);
    CHECK(IDirect3DIndexBuffer9_Lock(index_a, 0, 0, &shadow, 0), 17);
    guest_indices = (volatile WORD*)shadow;
    for (i = 0; i < 64; ++i) guest_indices[i] = 8;
    for (i = 0; i < 6; ++i) guest_indices[10 + i] = quad_indices[i];
    CHECK(IDirect3DIndexBuffer9_Unlock(index_a), 18);

    CHECK(IDirect3DDevice9_CreateIndexBuffer(device, 128, D3DUSAGE_WRITEONLY,
        D3DFMT_INDEX16, D3DPOOL_DEFAULT, &index_b, NULL), 19);
    CHECK(IDirect3DIndexBuffer9_Lock(index_b, 0, 0, &shadow, 0), 20);
    guest_indices = (volatile WORD*)shadow;
    for (i = 0; i < 6; ++i) guest_indices[i] = quad_indices[i];
    CHECK(IDirect3DIndexBuffer9_Unlock(index_b), 21);

    color = 0xFF0000FFu;
    for (i = 0; i < 90; ++i) {
        /* No ABI x86, o Z float ocupa um dword na pilha. Passa os bits de 0.0f. */
        CHECK(((ClearWords)device->lpVtbl->Clear)(device, 0, NULL, D3DCLEAR_TARGET, color, 0, 0), 11);
        color += 0x1FFFEu;
        CHECK(IDirect3DDevice9_BeginScene(device), 12);
        CHECK(IDirect3DDevice9_SetIndices(device, index_a), 22);
        CHECK(IDirect3DDevice9_DrawIndexedPrimitive(device, D3DPT_TRIANGLELIST, 0, 0, 4, 10, 2), 23);
        CHECK(IDirect3DDevice9_SetIndices(device, index_b), 24);
        CHECK(IDirect3DDevice9_DrawIndexedPrimitive(device, D3DPT_TRIANGLELIST, 4, 0, 4, 0, 2), 25);
        CHECK(IDirect3DDevice9_EndScene(device), 14);
        CHECK(IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL), 15);
        Sleep(16);
    }
    IDirect3DDevice9_SetIndices(device, NULL);
    IDirect3DIndexBuffer9_Release(index_b);
    IDirect3DIndexBuffer9_Release(index_a);
    IDirect3DDevice9_SetStreamSource(device, 0, NULL, 0, 0);
    IDirect3DVertexBuffer9_Release(buffer);
    IDirect3DDevice9_Release(device);
    IDirect3D9_Release(d3d);
    ExitProcess(0);
}
