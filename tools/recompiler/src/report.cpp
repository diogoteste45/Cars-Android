#include "cars/analysis.hpp"
#include <Zydis/Zydis.h>
#include <algorithm>
#include <fstream>
#include <unordered_set>
#include <iomanip>
#include <stdexcept>
namespace cars {
namespace {
void quote(std::ostream& o,const std::string& s) {o<<'"'; for(unsigned char c:s) { switch(c) {case '"':o<<"\\\"";break;case '\\':o<<"\\\\";break;case '\n':o<<"\\n";break;case '\r':o<<"\\r";break;case '\t':o<<"\\t";break;default: if(c<32) {const char* h="0123456789abcdef";o<<"\\u00"<<h[c>>4]<<h[c&15];} else o<<char(c);}} o<<'"';}
void addresses(std::ostream& o,const std::set<u32>& s) {o<<'[';bool first=true;for(auto a:s){if(!first)o<<',';first=false;quote(o,hex(a));}o<<']';}
void sites(std::ostream& o,const std::vector<Site>& v) {o<<'[';bool first=true;for(const auto& s:v){if(!first)o<<',';first=false;o<<"\n    {\"va\":";quote(o,hex(s.address));o<<",\"type\":";quote(o,s.type);o<<",\"detail\":";quote(o,s.detail);o<<'}';}o<<']';}
// O nome PE é um campo de bytes e pode não conter UTF-8 válido.
std::string section_label(const std::string& name) {
    std::string result;
    const char* digits = "0123456789abcdef";
    for (unsigned char c : name) {
        if (c < 127) result += static_cast<char>(c);
        else {
            result += "\\x";
            result += digits[c >> 4];
            result += digits[c & 15];
        }
    }
    return result;
}

struct SectionEvidence {
    u64 decoded = 0, decoded_bytes = 0, thunk_slots = 0, absolute_writes = 0, write_from_same = 0, dynamic_writers = 0;
    std::map<std::size_t, u64> callers;
    std::vector<std::pair<u32, u32>> examples;
};

void section_evidence(std::ostream& out, const Pe& pe, const Analysis& a) {
    std::vector<SectionEvidence> evidence(pe.sections.size());
    const auto section_at = [&](u64 va) {
        for (std::size_t i = 0; i < pe.sections.size(); ++i) {
            const auto& section = pe.sections[i];
            const auto start = u64{pe.image_base} + section.rva;
            if (va >= start && va - start < std::max(section.virtual_size, section.raw_size)) return i;
        }
        return pe.sections.size();
    };

    ZydisDecoder decoder;
    if (!ZYAN_SUCCESS(ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LEGACY_32, ZYDIS_STACK_WIDTH_32)))
        throw std::runtime_error("Falha ao iniciar Zydis para auditoria de seções");
    struct ThunkStats {u64 total=0, push_call=0;std::map<u32,u64> dispatchers;};
    std::map<std::size_t,ThunkStats> thunk_stats;
    std::unordered_set<u32> seen;
    for (const auto& [start, function] : a.functions) {
        (void)start;
        for (u32 va : function.instructions) {
            if (!seen.insert(va).second) continue;
            const auto source = section_at(va);
            if (source == pe.sections.size()) continue;
            const auto bytes = pe.code_view(va);
            ZydisDecodedInstruction ins{};
            ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT]{};
            if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, bytes.data(), bytes.size(), &ins, ops))) continue;
            ++evidence[source].decoded;
            evidence[source].decoded_bytes+=ins.length;
            if((ins.meta.category==ZYDIS_CATEGORY_CALL||ins.mnemonic==ZYDIS_MNEMONIC_JMP)&&ins.operand_count_visible&&ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY&&ops[0].mem.base==ZYDIS_REGISTER_NONE&&ops[0].mem.index==ZYDIS_REGISTER_NONE){
                ZyanU64 slot=0;if(ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&ins,&ops[0],va,&slot))&&slot<=0xffffffffu){auto rv=pe.rva(static_cast<u32>(slot));if(rv){auto target=pe.read32(*rv);if(target){auto dest=section_at(*target);if(dest<evidence.size()&&pe.sections[dest].executable()){
                        ++evidence[dest].thunk_slots;
                        if(!a.verified_only&&ins.mnemonic==ZYDIS_MNEMONIC_JMP){
                            auto& stats=thunk_stats[dest];++stats.total;
                            ZydisDecodedInstruction first{},second{};ZydisDecodedOperand fo[ZYDIS_MAX_OPERAND_COUNT]{},so[ZYDIS_MAX_OPERAND_COUNT]{};
                            auto t=pe.code_view(*target);
                            if(ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,t.data(),t.size(),&first,fo))&&first.mnemonic==ZYDIS_MNEMONIC_PUSH&&first.operand_count_visible==1&&fo[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE){
                                auto next=pe.code_view(*target+first.length);
                                if(ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,next.data(),next.size(),&second,so))&&second.mnemonic==ZYDIS_MNEMONIC_CALL&&second.operand_count_visible==1&&so[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE&&so[0].imm.is_relative){
                                    ZyanU64 dispatcher=0;if(ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&second,&so[0],*target+first.length,&dispatcher))&&dispatcher<=0xffffffffu){++stats.push_call;++stats.dispatchers[static_cast<u32>(dispatcher)];}
                                }
                            }
                        }
                    }}}}
            }
            if (ins.meta.category == ZYDIS_CATEGORY_CALL && ins.operand_count_visible &&
                ops[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && ops[0].imm.is_relative) {
                ZyanU64 target = 0;
                if (ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&ins, &ops[0], va, &target))) {
                    const auto destination = section_at(target);
                    if (destination != pe.sections.size()) ++evidence[destination].callers[source];
                }
            }
            bool dynamic = false;
            for (unsigned index = 0; index < ins.operand_count; ++index) {
                const auto& op = ops[index];
                if (op.type != ZYDIS_OPERAND_TYPE_MEMORY || !(op.actions & ZYDIS_OPERAND_ACTION_MASK_WRITE)) continue;
                if (op.visibility == ZYDIS_OPERAND_VISIBILITY_HIDDEN &&
                    op.mem.segment == ZYDIS_REGISTER_SS &&
                    (op.mem.base == ZYDIS_REGISTER_ESP || op.mem.base == ZYDIS_REGISTER_EBP)) continue;
                ZyanU64 target = 0;
                if (op.mem.segment == ZYDIS_REGISTER_FS || op.mem.segment == ZYDIS_REGISTER_GS ||
                    !ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&ins, &op, va, &target))) {
                    dynamic = true;
                    continue;
                }
                const auto destination = section_at(target);
                if (destination == pe.sections.size() || !pe.sections[destination].executable()) continue;
                auto& hits = evidence[destination];
                ++hits.absolute_writes;
                if (source == destination) ++hits.write_from_same;
                if (hits.examples.size() < 8) hits.examples.emplace_back(va, static_cast<u32>(target));
            }
            if (dynamic) ++evidence[source].dynamic_writers;
        }
    }

    out << ",\n  \"section_evidence\":[";
    for (std::size_t i = 0; i < pe.sections.size(); ++i) {
        if (i) out << ',';
        const auto& section = pe.sections[i];
        const auto& info = evidence[i];
        out << "\n    {\"index\":" << i << ",\"name\":";
        quote(out, section_label(section.name));
        out << ",\"rva\":";
        quote(out, hex(section.rva));
        const auto raw = section.raw_size ? pe.view(section.rva) : std::span<const u8>{};
        const auto raw_length = std::min<std::size_t>(raw.size(),section.raw_size);
        out << ",\"raw_zero_bytes\":" << std::count(raw.begin(),raw.begin()+raw_length,0)
            << ",\"virtual_tail_bytes\":" << (section.virtual_size>section.raw_size?section.virtual_size-section.raw_size:0);
        out << ",\"virtual_size\":" << section.virtual_size << ",\"raw_size\":" << section.raw_size
            << ",\"characteristics\":" << section.characteristics
            << ",\"entry\":" << (section_at(u64{pe.image_base} + pe.entry_rva) == i ? "true" : "false")
            << ",\"decoded_sites\":" << info.decoded << ",\"decoded_bytes_sum\":" << info.decoded_bytes << ",\"absolute_thunk_sites_targeting_section\":" << info.thunk_slots << ",\"dynamic_write_sites\":" << info.dynamic_writers
            << ",\"absolute_writes_to_executable\":" << info.absolute_writes
            << ",\"absolute_writes_from_same_section\":" << info.write_from_same << ",\"callers\":[";
        bool first = true;
        for (const auto& [source, count] : info.callers) {
            if (!first) out << ',';
            first = false;
            out << "{\"section\":" << source << ",\"sites\":" << count << '}';
        }
        out << "],\"write_examples\":[";
        first = true;
        for (const auto& [site, target] : info.examples) {
            if (!first) out << ',';
            first = false;
            out << "{\"site\":";
            quote(out, hex(site));
            out << ",\"target\":";
            quote(out, hex(target));
            out << '}';
        }
        out << "]}";
    }
    out << "],\n  \"thunk_pattern_measurements\":[";
    bool comma=false;
    for(const auto& [index,stats]:thunk_stats){
        if(comma)out<<',';comma=true;out<<"{\"section\":";quote(out,section_label(pe.sections[index].name));
        out<<",\"jmp_sites\":"<<stats.total<<",\"push_imm_call_rel\":"<<stats.push_call<<",\"other\":"<<stats.total-stats.push_call<<",\"distinct_dispatchers\":"<<stats.dispatchers.size()<<",\"dispatcher_samples\":[";
        bool inner=false;
        for(const auto& [va,count]:stats.dispatchers){
            if(inner)out<<',';inner=true;out<<"{\"site_count\":"<<count<<",\"decoded_bytes_candidate\":";
            auto f=a.functions.find(va);if(f==a.functions.end())out<<"null";else out<<f->second.decoded_bytes;out<<'}';
        }
        out<<"]}";
    }
    out<<"]";
}

}
void write_report(const Pe& p,const Analysis& a,const std::filesystem::path& path) {
    std::ofstream o(path); if(!o) throw std::runtime_error("Não foi possível criar relatório");
    o<<"{\n  \"schema\":1,\n  \"phase\":1,\n  \"image_base\":";quote(o,hex(p.image_base));o<<",\n  \"entry_rva\":";quote(o,hex(p.entry_rva));
    o<<",\n  \"image_size\":"<<p.image_size<<",\n  \"dll\":"<<(p.dll?"true":"false")<<",\n  \"complete_within_budget\":"<<(a.complete?"true":"false")<<",\n  \"summary\":{\"function_candidates\":"<<a.functions.size()<<",\"instruction_visits\":"<<a.instruction_count<<",\"unresolved_indirect\":"<<a.unresolved.size()<<",\"decode_errors\":"<<a.decode_errors.size()<<",\"unsupported_instructions\":null,\"imports\":"<<p.imports.size()<<"},\n  \"support_status\":\"Geração C++ não avaliada na fase 1\",\n  \"sections\":[";
    bool first=true; for(const auto& s:p.sections){if(!first)o<<',';first=false;o<<"\n    {\"name\":";quote(o,section_label(s.name));o<<",\"rva\":";quote(o,hex(s.rva));o<<",\"virtual_size\":"<<s.virtual_size<<",\"raw_size\":"<<s.raw_size<<",\"executable\":"<<(s.executable()?"true":"false")<<'}';}o<<"],\n  \"functions\":[";
    first=true;for(const auto& [va,f]:a.functions){if(!first)o<<',';first=false;o<<"\n    {\"va\":";quote(o,hex(va));o<<",\"rva\":";quote(o,hex(va-p.image_base));o<<",\"sources\":[";bool ff=true;for(const auto& s:f.sources){if(!ff)o<<',';ff=false;quote(o,s);}o<<"],\"decoded_bytes\":"<<f.decoded_bytes<<",\"zero_bytes\":"<<f.zero_bytes<<",\"instructions\":";addresses(o,f.instructions);o<<",\"direct_calls\":";addresses(o,f.direct_calls);o<<",\"direct_branches\":";addresses(o,f.direct_branches);o<<'}';}
    o<<"],\n  \"imports\":[";first=true;for(const auto& i:p.imports){if(!first)o<<',';first=false;o<<"\n    {\"iat_va\":";quote(o,hex(i.iat_va));o<<",\"dll\":";quote(o,i.dll);o<<",\"name\":";quote(o,i.name);o<<'}';}
    o<<"],\n  \"pointer_table_targets\":{";first=true;for(const auto& [section,n]:a.pointer_table_targets){if(!first)o<<',';first=false;quote(o,section_label(section));o<<':'<<n;}o<<"},\n  \"mnemonics\":{";first=true;for(const auto& [m,n]:a.mnemonics){if(!first)o<<',';first=false;quote(o,m);o<<':'<<n;}o<<"},\n  \"unresolved\":";sites(o,a.unresolved);o<<",\n  \"rdata_isolated_candidates\":";sites(o,a.rdata_candidates);o<<",\n  \"decode_errors\":";sites(o,a.decode_errors);o<<",\n  \"jump_table_candidates\":";sites(o,a.jump_table_candidates);o<<",\n  \"import_calls\":";sites(o,a.import_calls);o<<",\n  \"external_branches\":";sites(o,a.external_branches);o<<",\n  \"discovery_cuts\":";sites(o,a.discovery_cuts);o<<",\n  \"warnings\":[";first=true;for(const auto& w:a.warnings){if(!first)o<<',';first=false;quote(o,w);}o<<"]";section_evidence(o,p,a);o<<"\n}\n";if(!o)throw std::runtime_error("Falha ao gravar relatório");
}
}
