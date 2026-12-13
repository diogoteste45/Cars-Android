#pragma once
#include "cars_runtime.hpp"
#include <string_view>
#include <string>
#include <unordered_map>

namespace cars::hle {
struct ImportAbi {
    std::string_view name;
    unsigned words;
    bool callee_pops;
};
constexpr bool stdcall = true, cdecl = false;
inline constexpr ImportAbi import_abi[] = {
#define CARS_MISSING(dll, name, argc, convention) {dll "!" name, argc, convention},
#define CARS_GRAPHICS CARS_MISSING
#define CARS_IMPORT(dll, name, argc, convention, handler) CARS_MISSING(dll, #name, argc, convention)
#include "imports.def"
#undef CARS_IMPORT
#undef CARS_GRAPHICS
#undef CARS_MISSING
};
std::string lower(std::string s);

// Preserve the first declared signature, just like the previous linear scan.
// Trace callers already normalize their event key, including dynamically bound APIs.
inline const ImportAbi* find_import_abi(const std::string& normalized_name) {
    static const auto index = [] {
        std::unordered_map<std::string, const ImportAbi*> entries;
        for (const auto& abi : import_abi)
            entries.try_emplace(lower(std::string(abi.name)), &abi);
        return entries;
    }();
    const auto it = index.find(normalized_name);
    return it == index.end() ? nullptr : it->second;
}

// Apenas para sondagem: APIs ausentes continuam sem implementação.
inline void return_missing_import(X86Context& ctx, std::uint8_t* base, const ImportAbi& abi) {
    cars_store32(base, cars_fs_base(ctx) + 0x34, 120); // ERROR_CALL_NOT_IMPLEMENTED
    ctx.eax = 0;
    ctx.eip_atual = cars_load32(base, ctx.esp);
    ctx.esp += 4 + (abi.callee_pops ? 4 * abi.words : 0);
}
}
