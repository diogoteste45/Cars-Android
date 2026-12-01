import json
import pathlib
import sys

report = json.loads(pathlib.Path(sys.argv[1]).read_text(encoding="utf-8"))
if not report["complete_within_budget"]:
    raise SystemExit("Análise do PE32 ficou incompleta")
address = int(report["image_base"], 16) + int(report["entry_rva"], 16)
destination = pathlib.Path(sys.argv[2])
log = (destination / "instrucoes_nao_suportadas.txt").read_text(encoding="utf-8")
if len(log.splitlines()) != 1:
    raise SystemExit("Executável de teste contém instruções ou fluxo não suportados: " + log)
source = f"""#include "cars_runtime.hpp"
#include <cstdint>
#include <array>
extern "C" void __imp__sub_{address:08X}(X86Context&, std::uint8_t*);
int main() {{
    for (std::uint32_t value : {{0u, 1u, 35u, 0xffffffffu}}) {{
        std::array<std::uint8_t,128> mem{{}};
        mem[32]=0x78;mem[33]=0x56;mem[34]=0x34;mem[35]=0x12;
        for(unsigned i=0;i<4;i++) mem[36+i]=std::uint8_t(value>>(i*8));
        X86Context ctx;ctx.esp=32;
        __imp__sub_{address:08X}(ctx,mem.data());
        if(ctx.eax!=value+7u || ctx.esp!=36 || ctx.eip_atual!=0x12345678u) return 1;
    }}
    return 0;
}}
"""
(destination / "verificar.cpp").write_text(source, encoding="utf-8")
print("Teste MSVC preparado para a entrada", hex(address))
