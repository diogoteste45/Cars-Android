#pragma once
#include "cars_runtime.hpp"
#include <string_view>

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
// Apenas para sondagem: APIs ausentes continuam sem implementação.
inline void return_missing_import(X86Context& ctx, std::uint8_t* base, const ImportAbi& abi) {
    cars_store32(base, cars_fs_base(ctx) + 0x34, 120); // ERROR_CALL_NOT_IMPLEMENTED
    ctx.eax = 0;
    ctx.eip_atual = cars_load32(base, ctx.esp);
    ctx.esp += 4 + (abi.callee_pops ? 4 * abi.words : 0);
}
}
