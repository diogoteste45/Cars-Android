#include "cars/analysis.hpp"
#include "cars/codegen.hpp"
#include <iostream>
#include <stdexcept>
#include <string_view>
#include "cars/coverage.hpp"
int main(int argc,char** argv) {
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
                if (audited) observed_entries.insert(c.functions_va.begin(), c.functions_va.end());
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
