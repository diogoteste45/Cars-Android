#pragma once
#include "dfd_runtime.hpp"
#include <string_view>

namespace dfd::hle {
struct ImportAbi {
    std::string_view name;
    unsigned words;
    bool callee_pops;
};
constexpr bool stdcall = true, cdecl = false;
inline constexpr ImportAbi import_abi[] = {
#define DFD_MISSING(dll, name, argc, convention) {dll "!" name, argc, convention},
#define DFD_GRAPHICS DFD_MISSING
#define DFD_IMPORT(dll, name, argc, convention, handler) DFD_MISSING(dll, #name, argc, convention)
#include "imports.def"
#undef DFD_IMPORT
#undef DFD_GRAPHICS
#undef DFD_MISSING
};
// Apenas para sondagem: APIs ausentes continuam sem implementação.
inline void return_missing_import(X86Context& ctx, std::uint8_t* base, const ImportAbi& abi) {
    dfd_store32(base, dfd_fs_base(ctx) + 0x34, 120); // ERROR_CALL_NOT_IMPLEMENTED
    ctx.eax = 0;
    ctx.eip_atual = dfd_load32(base, ctx.esp);
    ctx.esp += 4 + (abi.callee_pops ? 4 * abi.words : 0);
}
}
