#include "dfd/analysis.hpp"
#include "dfd/codegen.hpp"
#include <iostream>
#include <stdexcept>
int main(int argc,char** argv) {
    if(argc==6 && std::string(argv[1])=="--emit") {
        try {
            auto pe=dfd::Pe::load(argv[2]);auto c=dfd::read_config(argv[3]);auto a=dfd::discover(pe,c);dfd::write_report(pe,a,argv[4]);
            auto result=dfd::generate_cpp(pe,a,argv[5]);
            std::cout<<"[DFD] Funções geradas: "<<result.functions<<" | traps gerados: "<<result.unsupported<<'\n';
            return 0;
        } catch(const std::exception& e){std::cerr<<"[ERRO] "<<e.what()<<'\n';return 1;}
    }
    if(argc==2 && std::string(argv[1])=="--help") {std::cout<<"DFDRecomp 0.1 — análise PE32\nUso: dfdrecomp <jogo.exe|dll> <config.toml> <relatorio.json>\n";return 0;}
    if(argc!=4){std::cerr<<"Uso: dfdrecomp <jogo.exe|dll> <config.toml> <relatorio.json>\n";return 2;}
    try {auto pe=dfd::Pe::load(argv[1]); auto config=dfd::read_config(argv[2]); auto a=dfd::discover(pe,config);dfd::write_report(pe,a,argv[3]);
        std::cout<<"[DFD] Base: "<<dfd::hex(pe.image_base)<<" | candidatos: "<<a.functions.size()<<" | visitas: "<<a.instruction_count<<" | indiretos: "<<a.unresolved.size()<<" | falhas de decodificação: "<<a.decode_errors.size()<<'\n';
        for(const auto& w:a.warnings)std::cerr<<"[AVISO] "<<w<<'\n';
        for(const auto& e:a.decode_errors)std::cerr<<"[AVISO] "<<dfd::hex(e.address)<<": "<<e.detail<<'\n';
        std::cout<<"[DFD] Relatório: "<<argv[3]<<". Suporte à geração ainda não avaliado.\n";return a.complete?0:3;
    } catch(const std::exception& e){std::cerr<<"[ERRO] "<<e.what()<<'\n';return 1;}
}
