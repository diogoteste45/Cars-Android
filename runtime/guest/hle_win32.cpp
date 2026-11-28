#include "hle.hpp"
#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace dfd::hle {
namespace {
Runtime& rt() { return *g_rt; }
u32 arg(X86Context& c, std::uint8_t* b, unsigned i) { return dfd_load32(b, c.esp + 4 + 4 * i); }
void ret(X86Context& c, std::uint8_t* b, u32 eax, unsigned nargs) { c.eax = eax; c.eip_atual = dfd_load32(b, c.esp); c.esp += 4 + 4 * nargs; }
std::string cstr(std::uint8_t* b, u32 a, std::size_t max = 256) {
    std::string s; for (std::size_t i = 0; i < max; ++i) { const char ch = char(b[std::uint32_t(a + i)]); if (!ch) return s; s += ch; }
    throw std::runtime_error("string do convidado sem terminador");
}
// CreateWindowExA(exStyle, class, title, style, x, y, w, h, parent, menu, instance, param)  [12 dwords]
// Só a classe predefinida "STATIC" é aceita: evita RegisterClass/WndProc (callback do convidado) nesta fase.
void CreateWindowExA(X86Context& c, std::uint8_t* b) {
    if (cstr(b, arg(c, b, 1), 64) != "STATIC") throw std::runtime_error("CreateWindowExA: só a classe STATIC é suportada");
    const std::string title = arg(c, b, 2) ? cstr(b, arg(c, b, 2)) : "";
    const int x = static_cast<int>(arg(c, b, 4)), y = static_cast<int>(arg(c, b, 5)), w = static_cast<int>(arg(c, b, 6)), h = static_cast<int>(arg(c, b, 7));
    if (!rt().window) throw std::runtime_error("sem backend de janela");
    void* native = rt().window->create(title.c_str(), x, y, w, h);
    if (!native) { ret(c, b, 0, 12); return; }
    const u32 g = rt().next_hwnd; rt().next_hwnd += 4; rt().hwnds[g] = native;
    ret(c, b, g, 12);
}
void Sleep(X86Context& c, std::uint8_t* b) {
    std::this_thread::sleep_for(std::chrono::milliseconds(arg(c, b, 0)));
    if (rt().window) rt().window->pump();
    ret(c, b, 0, 1);
}
// Perfil de compatibilidade Win32 para jogos da época do Windows XP.
void GetVersionExA(X86Context& c, std::uint8_t* b) {
    const u32 buffer = arg(c, b, 0);
    const u32 size = buffer ? dfd_load32(b, buffer) : 0;
    if (size != 148 && size != 156) {
        dfd_store32(b, dfd_fs_base(c) + 0x34, 87); // ERROR_INVALID_PARAMETER
        ret(c, b, 0, 1);
        return;
    }
    std::memset(b + buffer + 4, 0, size - 4);
    dfd_store32(b, buffer + 4, 5);
    dfd_store32(b, buffer + 8, 1);
    dfd_store32(b, buffer + 12, 2600);
    dfd_store32(b, buffer + 16, 2); // VER_PLATFORM_WIN32_NT
    constexpr char service_pack[] = "Service Pack 3";
    std::memcpy(b + buffer + 20, service_pack, sizeof(service_pack));
    if (size == 156) {
        dfd_store_n(b, buffer + 148, 3, 2);
        dfd_store_n(b, buffer + 152, 0x0100, 2); // VER_SUITE_SINGLEUSERTS
        b[buffer + 154] = 1; // VER_NT_WORKSTATION
    }
    if (rt().trace) std::cerr << "[DFD] GetVersionExA: Windows XP SP3, estrutura=" << size << '\n';
    ret(c, b, 1, 1);
}
void GetLastError(X86Context& c, std::uint8_t* b) {
    ret(c, b, dfd_load32(b, dfd_fs_base(c) + 0x34), 0);
}
void SetLastError(X86Context& c, std::uint8_t* b) {
    dfd_store32(b, dfd_fs_base(c) + 0x34, arg(c, b, 0));
    ret(c, b, 0, 1);
}
void ExitProcess(X86Context& c, std::uint8_t* b) { throw GuestExit{static_cast<int>(arg(c, b, 0))}; }
}  // namespace
void init_win32(ImportTable& t) {
    t["user32.dll!createwindowexa"] = &CreateWindowExA;
    t["kernel32.dll!getversionexa"] = &GetVersionExA;
    t["kernel32.dll!getlasterror"] = &GetLastError;
    t["kernel32.dll!setlasterror"] = &SetLastError;
    t["kernel32.dll!sleep"] = &Sleep;
    t["kernel32.dll!exitprocess"] = &ExitProcess;
}
}  // namespace dfd::hle
