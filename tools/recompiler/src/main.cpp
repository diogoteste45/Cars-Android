#include "cars/analysis.hpp"
#include "cars/direct_forms.hpp"
#include <array>
#include <charconv>
#include "cars/codegen.hpp"
#include <iostream>
#include <stdexcept>
#include <string_view>
#include "cars/coverage.hpp"
namespace {
int classify_direct_forms() {
    ZydisDecoder decoder{};
    if (!ZYAN_SUCCESS(ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LEGACY_32, ZYDIS_STACK_WIDTH_32)))
        return 1;
    for (std::string hex; std::getline(std::cin, hex);) {
        std::array<uint8_t, 15> bytes{};
        bool valid = !hex.empty() && hex.size() <= 30 && hex.size() % 2 == 0;
        for (std::size_t i = 0; valid && i < hex.size(); i += 2) {
            unsigned byte{};
            const auto end = hex.data() + i + 2;
            auto parsed = std::from_chars(end - 2, end, byte, 16);
            valid = parsed.ec == std::errc{} && parsed.ptr == end;
            bytes[i / 2] = static_cast<uint8_t>(byte);
        }
        ZydisDecodedInstruction ins{};
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT]{};
        if (!valid || !ZYAN_SUCCESS(ZydisDecoderDecodeFull(
                &decoder, bytes.data(), hex.size() / 2, &ins, operands)) || ins.length != hex.size() / 2) {
            std::cout << "decode-disagreement\n";
        } else if (cars::direct::supported(ins, operands)) {
            std::cout << "supported\n";
        } else {
            std::cout << cars::direct::form(ins, operands) << '\n';
        }
    }
    return 0;
}
}
int main(int argc,char** argv) {
    if(argc==2 && std::string_view(argv[1])=="--classify-direct-forms") return classify_direct_forms();
    const bool seeded=argc>=8&&std::string_view(argv[6])=="--seeds-coverage";
    const bool verified=seeded&&argc>=9&&std::string_view(argv[8])=="--verified-only";
    const bool audited=verified&&argc>=11&&std::string_view(argv[9])=="--writes-audit";
    const bool dynamic=audited&&argc==13&&std::string_view(argv[11])=="--dynamic-generations";
    const bool emit_options=argc==6||(argc==8&&seeded)||(argc==9&&verified)||(argc==11&&audited)||dynamic;
    if(emit_options && std::string_view(argv[1])=="--emit") {
        try {
            auto pe=cars::Pe::load(argv[2]);auto c=cars::read_config(argv[3]);cars::Analysis a;
            if(argc>=9){
                std::set<cars::u32> observed_entries;
                std::vector<std::pair<cars::u32,cars::u64>> exclusions;
                const auto blocks=cars::read_verified_blocks(pe,argv[7],audited?argv[10]:"",&observed_entries,
                                                             audited?&exclusions:nullptr,dynamic?argv[12]:"");
                a=cars::discover_verified_blocks(pe,blocks,observed_entries,audited?&exclusions:nullptr);
            }
            else {if(argc==8)c.coverage_seeds=cars::read_coverage(pe,argv[7]);a=cars::discover(pe,c);}
            cars::write_report(pe,a,argv[4]);
            if(argc>=9 && (!pe.entry_rva || !a.functions.contains(pe.image_base+pe.entry_rva)))
                throw std::runtime_error("AOT entry "+cars::hex(pe.image_base+pe.entry_rva)+" is outside verified static blocks; see the analysis report");
            auto result=cars::generate_cpp(pe,a,argv[5]);
            std::cout<<"[CARS] Funções geradas: "<<result.functions<<" | traps gerados: "<<result.unsupported<<'\n';
            return 0;
        } catch(const std::exception& e){std::cerr<<"[ERRO] "<<e.what()<<'\n';return 1;}
    }
    if(argc==2 && std::string(argv[1])=="--help") {std::cout<<"CarsRecomp 0.1 — análise PE32\nUso: carsrecomp <jogo.exe|dll> <config.toml> <relatorio.json>\n";return 0;}
    if(argc!=4){std::cerr<<"Uso: carsrecomp <jogo.exe|dll> <config.toml> <relatorio.json>\n";return 2;}
    try {auto pe=cars::Pe::load(argv[1]); auto config=cars::read_config(argv[2]); auto a=cars::discover(pe,config);cars::write_report(pe,a,argv[3]);
        std::cout<<"[CARS] Base: "<<cars::hex(pe.image_base)<<" | candidatos: "<<a.functions.size()<<" | visitas: "<<a.instruction_count<<" | indiretos: "<<a.unresolved.size()<<" | falhas de decodificação: "<<a.decode_errors.size()<<'\n';
        for(const auto& w:a.warnings)std::cerr<<"[AVISO] "<<w<<'\n';
        for(const auto& e:a.decode_errors)std::cerr<<"[AVISO] "<<cars::hex(e.address)<<": "<<e.detail<<'\n';
        std::cout<<"[CARS] Relatório: "<<argv[3]<<". Suporte à geração ainda não avaliado.\n";return a.complete?0:3;
    } catch(const std::exception& e){std::cerr<<"[ERRO] "<<e.what()<<'\n';return 1;}
}
