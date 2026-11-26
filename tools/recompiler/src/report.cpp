#include "dfd/analysis.hpp"
#include <fstream>
#include <iomanip>
#include <stdexcept>
namespace dfd {
namespace {
void quote(std::ostream& o,const std::string& s) {o<<'"'; for(unsigned char c:s) { switch(c) {case '"':o<<"\\\"";break;case '\\':o<<"\\\\";break;case '\n':o<<"\\n";break;case '\r':o<<"\\r";break;case '\t':o<<"\\t";break;default: if(c<32) {const char* h="0123456789abcdef";o<<"\\u00"<<h[c>>4]<<h[c&15];} else o<<char(c);}} o<<'"';}
void addresses(std::ostream& o,const std::set<u32>& s) {o<<'[';bool first=true;for(auto a:s){if(!first)o<<',';first=false;quote(o,hex(a));}o<<']';}
void sites(std::ostream& o,const std::vector<Site>& v) {o<<'[';bool first=true;for(const auto& s:v){if(!first)o<<',';first=false;o<<"\n    {\"va\":";quote(o,hex(s.address));o<<",\"type\":";quote(o,s.type);o<<",\"detail\":";quote(o,s.detail);o<<'}';}o<<']';}
}
void write_report(const Pe& p,const Analysis& a,const std::filesystem::path& path) {
    std::ofstream o(path); if(!o) throw std::runtime_error("Não foi possível criar relatório");
    o<<"{\n  \"schema\":1,\n  \"phase\":1,\n  \"image_base\":";quote(o,hex(p.image_base));o<<",\n  \"entry_rva\":";quote(o,hex(p.entry_rva));
    o<<",\n  \"image_size\":"<<p.image_size<<",\n  \"dll\":"<<(p.dll?"true":"false")<<",\n  \"complete_within_budget\":"<<(a.complete?"true":"false")<<",\n  \"summary\":{\"function_candidates\":"<<a.functions.size()<<",\"instruction_visits\":"<<a.instruction_count<<",\"unresolved_indirect\":"<<a.unresolved.size()<<",\"decode_errors\":"<<a.decode_errors.size()<<",\"unsupported_instructions\":null,\"imports\":"<<p.imports.size()<<"},\n  \"support_status\":\"Geração C++ não avaliada na fase 1\",\n  \"sections\":[";
    bool first=true; for(const auto& s:p.sections){if(!first)o<<',';first=false;o<<"\n    {\"name\":";quote(o,s.name);o<<",\"rva\":";quote(o,hex(s.rva));o<<",\"virtual_size\":"<<s.virtual_size<<",\"raw_size\":"<<s.raw_size<<",\"executable\":"<<(s.executable()?"true":"false")<<'}';}o<<"],\n  \"functions\":[";
    first=true;for(const auto& [va,f]:a.functions){if(!first)o<<',';first=false;o<<"\n    {\"va\":";quote(o,hex(va));o<<",\"rva\":";quote(o,hex(va-p.image_base));o<<",\"sources\":[";bool ff=true;for(const auto& s:f.sources){if(!ff)o<<',';ff=false;quote(o,s);}o<<"],\"instructions\":";addresses(o,f.instructions);o<<",\"direct_calls\":";addresses(o,f.direct_calls);o<<",\"direct_branches\":";addresses(o,f.direct_branches);o<<'}';}
    o<<"],\n  \"imports\":[";first=true;for(const auto& i:p.imports){if(!first)o<<',';first=false;o<<"\n    {\"iat_va\":";quote(o,hex(i.iat_va));o<<",\"dll\":";quote(o,i.dll);o<<",\"name\":";quote(o,i.name);o<<'}';}
    o<<"],\n  \"mnemonics\":{";first=true;for(const auto& [m,n]:a.mnemonics){if(!first)o<<',';first=false;quote(o,m);o<<':'<<n;}o<<"},\n  \"unresolved\":";sites(o,a.unresolved);o<<",\n  \"rdata_isolated_candidates\":";sites(o,a.rdata_candidates);o<<",\n  \"decode_errors\":";sites(o,a.decode_errors);o<<",\n  \"jump_table_candidates\":";sites(o,a.jump_table_candidates);o<<",\n  \"import_calls\":";sites(o,a.import_calls);o<<",\n  \"external_branches\":";sites(o,a.external_branches);o<<",\n  \"warnings\":[";first=true;for(const auto& w:a.warnings){if(!first)o<<',';first=false;quote(o,w);}o<<"]\n}\n";if(!o)throw std::runtime_error("Falha ao gravar relatório");
}
}
