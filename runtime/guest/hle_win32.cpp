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
void fail(X86Context& c, std::uint8_t* b, u32 error, unsigned nargs) {
    dfd_store32(b, dfd_fs_base(c) + 0x34, error);
    ret(c, b, 0, nargs);
}
std::string basename(std::string name) {
    const auto separator = name.find_last_of("\\/");
    if (separator != std::string::npos) name.erase(0, separator + 1);
    return lower(std::move(name));
}
u32 find_module(const std::string& name) {
    if (name == basename(rt().image_name)) return rt().image_base;
    for (const auto& [handle, module] : rt().modules)
        if (module.name == name) return handle;
    return 0;
}
void GetModuleHandleA(X86Context& c, std::uint8_t* b) {
    const auto address = arg(c, b, 0);
    const auto handle = address ? find_module(basename(cstr(b, address))) : rt().image_base;
    if (!handle) return fail(c, b, 126, 1);
    if (rt().trace) std::cerr << "[DFD] GetModuleHandleA: 0x" << std::hex << handle << std::dec << '\n';
    ret(c, b, handle, 1);
}
void LoadLibraryA(X86Context& c, std::uint8_t* b) {
    const auto address = arg(c, b, 0);
    if (!address) return fail(c, b, 87, 1);
    auto name = basename(cstr(b, address));
    if (name.find('.') == std::string::npos) name += ".dll";
    auto handle = find_module(name);
    if (handle == rt().image_base) return ret(c, b, handle, 1);
    if (!handle) {
        const auto prefix = name + "!";
        const auto first = rt().exports.lower_bound(prefix);
        if (first == rt().exports.end() || !first->first.starts_with(prefix)) {
            if (rt().trace) std::cerr << "[DFD] LoadLibraryA: módulo sem HLE " << name << '\n';
            return fail(c, b, 126, 1);
        }
        handle = rt().next_module++;
        rt().modules.emplace(handle, Runtime::Module{std::move(name), 0});
    }
    ++rt().modules.at(handle).references;
    ret(c, b, handle, 1);
}
void FreeLibrary(X86Context& c, std::uint8_t* b) {
    const auto handle = arg(c, b, 0);
    auto module = rt().modules.find(handle);
    if (module == rt().modules.end()) return fail(c, b, 6, 1);
    if (--module->second.references == 0) rt().modules.erase(module);
    ret(c, b, 1, 1);
}
void GetProcAddress(X86Context& c, std::uint8_t* b) {
    const auto module = rt().modules.find(arg(c, b, 0));
    if (module == rt().modules.end()) return fail(c, b, 127, 2);
    const auto address = arg(c, b, 1);
    if (address <= 0xffff) return fail(c, b, 127, 2);
    const auto name = cstr(b, address);
    const auto key = module->second.name + "!" + lower(name);
    const auto exact = module->second.name + "!" + name;
    bool exported = exact == "d3d9.dll!Direct3DCreate9";
#define DFD_IMPORT(dll, function, argc, convention, handler) \
    exported = exported || exact == dll "!" #function;
#include "imports.def"
#undef DFD_IMPORT
    const auto handler = rt().exports.find(key);
    if (!exported || handler == rt().exports.end()) {
        if (rt().trace) std::cerr << "[DFD] GetProcAddress: export sem HLE " << exact << '\n';
        return fail(c, b, 127, 2);
    }
    auto [thunk, inserted] = rt().import_thunks.try_emplace(key, 0);
    if (inserted) thunk->second = alloc_thunk(rt(), handler->second);
    if (rt().trace) rt().api_labels.try_emplace(thunk->second, exact);
    ret(c, b, thunk->second, 2);
}
void GetModuleFileNameA(X86Context& c, std::uint8_t* b) {
    const auto handle = arg(c, b, 0);
    const auto output = arg(c, b, 1);
    const auto capacity = arg(c, b, 2);
    if (!output || !capacity) return fail(c, b, 122, 3);
    std::string path;
    if (!handle || handle == rt().image_base) path = rt().image_name;
    else {
        const auto module = rt().modules.find(handle);
        if (module == rt().modules.end()) return fail(c, b, 6, 3);
        path = "C:\\WINDOWS\\system32\\" + module->second.name;
    }
    if (capacity <= path.size()) {
        std::memcpy(b + output, path.data(), capacity); // truncamento do perfil XP
        return ret(c, b, capacity, 3);
    }
    std::memcpy(b + output, path.c_str(), path.size() + 1);
    ret(c, b, static_cast<u32>(path.size()), 3);
}
void GetCurrentProcess(X86Context& c, std::uint8_t* b) { ret(c, b, 0xffffffffu, 0); }
void GetCurrentThread(X86Context& c, std::uint8_t* b) { ret(c, b, 0xfffffffeu, 0); }
void GetCurrentProcessId(X86Context& c, std::uint8_t* b) {
    ret(c, b, dfd_load32(b, dfd_fs_base(c) + 0x20), 0);
}
void GetCurrentThreadId(X86Context& c, std::uint8_t* b) {
    ret(c, b, dfd_load32(b, dfd_fs_base(c) + 0x24), 0);
}
void GetCommandLineA(X86Context& c, std::uint8_t* b) {
    ret(c, b, rt().command_line, 0);
}
void GetStartupInfoA(X86Context& c, std::uint8_t* b) {
    const auto address = arg(c, b, 0);
    if (!address) throw std::runtime_error("GetStartupInfoA: ponteiro nulo");
    constexpr u32 size = 68;
    std::memset(b + address, 0, size);
    dfd_store32(b, address, size);
    ret(c, b, 0, 1);
}
void ExitProcess(X86Context& c, std::uint8_t* b) { throw GuestExit{static_cast<int>(arg(c, b, 0))}; }
}  // namespace
void init_win32(ImportTable& t) {
#define DFD_IMPORT(dll, function, argc, convention, handler) \
    t[lower(dll "!" #function)] = &handler;
#include "imports.def"
#undef DFD_IMPORT
}
}  // namespace dfd::hle
