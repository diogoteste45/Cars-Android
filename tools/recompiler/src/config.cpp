#include "cars/analysis.hpp"
#include <toml++/toml.hpp>
#include <stdexcept>
namespace cars {
Config read_config(const std::filesystem::path& path) {
    // O parser TOML oficial da dependência valida sintaxe e tipos.
    auto t=toml::parse_file(path.string()); Config c;
    for(const auto& [key,val]:t) if(key.str()!="discovery") throw std::runtime_error("Chave TOML desconhecida: "+std::string(key.str()));
    if(t.contains("discovery") && !t["discovery"].is_table()) throw std::runtime_error("[discovery] precisa ser uma tabela");
    auto* table=t["discovery"].as_table(); if(!table) return c;
    for(const auto& [key,node]:*table) {
        auto k=key.str();
        if(k=="functions_va" || k=="functions_rva") {
            auto* arr=node.as_array(); if(!arr) throw std::runtime_error("Lista de endereços inválida");
            auto& out=k=="functions_va"?c.functions_va:c.functions_rva;
            for(const auto& n:*arr) { auto v=n.value_exact<std::int64_t>(); if(!v || *v<0 || *v>0xffffffffLL) throw std::runtime_error("Endereço TOML fora de uint32"); out.push_back(static_cast<u32>(*v)); }
        } else if(k=="function_pointer_ranges_va") {
            auto* arr=node.as_array(); if(!arr) throw std::runtime_error("Invalid function pointer ranges");
            for(const auto& n:*arr) {
                auto* pair=n.as_array(); if(!pair || pair->size()!=2) throw std::runtime_error("Expected [start,end] VA pair");
                auto lo=(*pair)[0].value_exact<std::int64_t>(), hi=(*pair)[1].value_exact<std::int64_t>();
                if(!lo || !hi || *lo<0 || *hi>0xffffffffLL || *hi<=*lo || (*lo&3) || (*hi&3) || *hi-*lo>4*65536) throw std::runtime_error("Invalid aligned function pointer range");
                c.function_pointer_ranges_va.push_back({static_cast<u32>(*lo),static_cast<u32>(*hi)});
            }
        } else if(k=="scan_rdata" || k=="scan_relocations" || k=="pdata_rva12" || k=="scan_all_pointer_tables") {
            auto v=node.value_exact<bool>(); if(!v) throw std::runtime_error("Esperado booleano em "+std::string(k));
            if(k=="scan_rdata") c.scan_rdata=*v; else if(k=="scan_relocations") c.scan_relocations=*v; else if(k=="pdata_rva12") c.pdata_rva12=*v; else c.scan_all_pointer_tables=*v;
        } else if(k=="max_instructions" || k=="max_function_bytes") {
            auto v=node.value_exact<std::int64_t>(); if(!v || *v<1 || *v>100000000) throw std::runtime_error("max_instructions inválido"); if(k=="max_instructions") c.max_instructions=static_cast<u32>(*v); else c.max_function_bytes=static_cast<u32>(*v);
        } else throw std::runtime_error("Chave discovery desconhecida: "+std::string(k));
    } return c;
}
}
