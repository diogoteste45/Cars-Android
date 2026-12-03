#include "cars/analysis.hpp"
#include <Zydis/Zydis.h>
#include <algorithm>
#include <deque>
#include <stdexcept>
namespace cars {
namespace {
bool padding(std::span<const u8> bytes) {
    return bytes.size() >= 16 && (bytes[0] == 0 || bytes[0] == 0xcc) &&
        std::all_of(bytes.begin(), bytes.begin()+16, [&](u8 value){ return value == bytes[0]; });
}
bool suspect(ZydisMnemonic m) {
    switch(m) {
        case ZYDIS_MNEMONIC_IN: case ZYDIS_MNEMONIC_OUT: case ZYDIS_MNEMONIC_INSB: case ZYDIS_MNEMONIC_INSW: case ZYDIS_MNEMONIC_INSD: case ZYDIS_MNEMONIC_OUTSB: case ZYDIS_MNEMONIC_OUTSW: case ZYDIS_MNEMONIC_OUTSD:
        case ZYDIS_MNEMONIC_INTO: case ZYDIS_MNEMONIC_CLI:
        case ZYDIS_MNEMONIC_ARPL: case ZYDIS_MNEMONIC_BOUND:
        case ZYDIS_MNEMONIC_INT1: case ZYDIS_MNEMONIC_AAM: case ZYDIS_MNEMONIC_LES: return true;
        default: return false;
    }
}
struct Decoded { ZydisDecodedInstruction ins{}; ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT]{}; };
std::optional<u32> direct_target(const Decoded& d,u32 a) {
    if(!d.ins.operand_count_visible || d.ops[0].type!=ZYDIS_OPERAND_TYPE_IMMEDIATE || !d.ops[0].imm.is_relative) return {};
    ZyanU64 x{}; if(!ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&d.ins,&d.ops[0],a,&x))) return {}; return static_cast<u32>(x);
}
std::optional<u32> absolute_slot(const Decoded& d,u32 a) {
    if(!d.ins.operand_count_visible || d.ops[0].type!=ZYDIS_OPERAND_TYPE_MEMORY || d.ins.address_width!=32) return {};
    const auto& m=d.ops[0].mem; if(m.base!=ZYDIS_REGISTER_NONE || m.index!=ZYDIS_REGISTER_NONE || !m.disp.has_displacement || m.segment==ZYDIS_REGISTER_FS || m.segment==ZYDIS_REGISTER_GS) return {};
    ZyanU64 x{}; if(!ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&d.ins,&d.ops[0],a,&x))) return {}; return static_cast<u32>(x);
}
}
Analysis discover(const Pe& pe,const Config& c) {
    Analysis result; result.block_mode=!c.coverage_seeds.empty(); result.warnings=pe.warnings; std::deque<u32> pending; std::deque<std::pair<u32,std::string>> vtables;
    std::map<u32,std::string> iat; for(const auto& i:pe.imports) iat[i.iat_va]=i.dll+"!"+i.name;
    auto seed=[&](u32 va,const std::string& source,bool warn=false) {
        if(!pe.code(va)) { if(warn) result.warnings.push_back("Semente fora de código: "+hex(va)+" ("+source+")"); return; }
        auto [it,inserted]=result.functions.try_emplace(va); it->second.sources.insert(source); if(inserted) pending.push_back(va);
    };
    if(pe.entry_rva) seed(*pe.va(pe.entry_rva),"entry_point",true);
    for(auto a:pe.exports) seed(a,"export");
    for(auto a:c.functions_va) seed(a,"toml_va",true);
    for(auto a:c.coverage_seeds) seed(a,"observed_block",true);
    for(auto r:c.functions_rva) { if(auto a=pe.va(r)) seed(*a,"toml_rva",true); else result.warnings.push_back("RVA manual fora da imagem: "+hex(r)); }
    for(const auto& range:c.function_pointer_ranges_va) {
        const auto lo=range[0], hi=range[1];
        if(hi<=lo || (lo&3u) || (hi&3u) || u64(hi)-lo>4u*65536u)
            throw std::runtime_error("Invalid aligned function pointer range");
        const auto first=pe.rva(lo), last=pe.rva(hi-1);
        if(!first || !last) throw std::runtime_error("Function pointer range outside PE");
        const auto section=std::find_if(pe.sections.begin(),pe.sections.end(),[&](const auto& s){
            return !s.executable() && *first>=s.rva && u64(*last)<u64(s.rva)+s.raw_size;
        });
        if(section==pe.sections.end()) throw std::runtime_error("Function pointer range must be in one file-backed data section");
        std::set<u32> targets;
        for(u32 slot=lo;slot<hi;slot+=4) {
            const auto address=pe.read32(*pe.rva(slot));
            if(!address) throw std::runtime_error("Unreadable function pointer slot "+hex(slot));
            if(!*address) continue;
            if(!pe.code(*address) || padding(pe.code_view(*address)))
                throw std::runtime_error("Invalid function pointer at "+hex(slot));
            targets.insert(*address);
        }
        for(auto target:targets) seed(target,"explicit_function_pointer_range",true);
        result.pointer_table_targets["explicit:"+hex(lo)]+=targets.size();
    }
    if(c.scan_relocations) for(auto r:pe.relocations) if(auto a=pe.read32(r)) seed(*a,"relocation_HIGHLOW");
    auto ascii_pointer=[](u32 va){unsigned count=0;for(unsigned i=0;i<4;++i){auto ch=(va>>(8*i))&255u;if(ch>=32&&ch<=126)++count;else if(ch!=0)return false;}return count>=3;};
    auto boundary=[&](u32 va){auto b=pe.code_view(va);auto prev=va?pe.code_view(va-1):std::span<const u8>{};return (b.size()>=3&&b[0]==0x55&&((b[1]==0x8b&&b[2]==0xec)||(b[1]==0x89&&b[2]==0xe5)))||(!prev.empty()&&(prev[0]==0xcc||prev[0]==0xc3));};
    for(const auto& s:pe.sections) {
        if(c.scan_all_pointer_tables || (c.scan_rdata && s.name==".rdata")) {
            // Ponteiros isolados podem ser dados; sequências são possíveis vtables.
            const std::string source=s.name==".rdata"?"rdata_pointer":"section_pointer:"+s.name;
            std::set<u32> section_targets;
            u64 off=(4u-((pe.image_base+s.rva)&3u))&3u;
            while(off+4<=s.raw_size) {
                u64 begin=off; std::vector<u32> group;
                while(off+4<=s.raw_size) {
                    auto a=pe.read32(s.rva+static_cast<u32>(off));
                    if(!a || !pe.code(*a)) break;
                    if(ascii_pointer(*a)||padding(pe.code_view(*a))){result.rdata_candidates.push_back({*a,"pointer_rejected","ASCII/padding; slot "+hex(pe.image_base+s.rva+static_cast<u32>(off))});break;}
                    group.push_back(*a); off+=4;
                }
                if(group.size()>=3 || (group.size()==2 && std::all_of(group.begin(),group.end(),boundary))) {
                    for(auto a:group) if(section_targets.insert(a).second) vtables.emplace_back(a,source);
                } else for(auto va:group) {
                    const auto bytes=pe.code_view(va);
                    const auto before=va?pe.code_view(va-1):std::span<const u8>{};
                    const bool prologue=bytes.size()>=3 && bytes[0]==0x55 && bytes[1]==0x8b && bytes[2]==0xec;
                    const bool boundary=!before.empty() && (before[0]==0xcc || before[0]==0xc3);
                    if(prologue || boundary) {
                        if(section_targets.insert(va).second) vtables.emplace_back(va,source);
                    } else result.rdata_candidates.push_back({va,"pointer_isolated","Ponteiro isolado em "+hex(pe.image_base+s.rva+static_cast<u32>(begin))+" ("+s.name+"); não analisado automaticamente"});
                }
                if(off==begin || (off+4<=s.raw_size)) off+=4;
            }
            result.pointer_table_targets[s.name]+=section_targets.size();
        }
        if(s.name==".pdata") {
            if(!c.pdata_rva12) {result.warnings.push_back(".pdata presente: PE32 x86 não padroniza registros de 12 bytes; habilite pdata_rva12 apenas se o formato for conhecido"); continue;}
            u32 size=s.virtual_size?std::min(s.virtual_size,s.raw_size):s.raw_size;
            for(u64 off=0;off+12<=size;off+=12) { auto r=s.rva+static_cast<u32>(off); auto begin=pe.read32(r),end=pe.read32(r+4); if(!begin || !end || !*begin || *begin>=*end) continue; auto a=pe.va(*begin),z=pe.va(*end-1); if(a && z && pe.code(*a) && pe.code(*z)) seed(*a,"pdata_rva12"); }
        }
    }
    ZydisDecoder decoder; if(!ZYAN_SUCCESS(ZydisDecoderInit(&decoder,ZYDIS_MACHINE_MODE_LEGACY_32,ZYDIS_STACK_WIDTH_32))) throw std::runtime_error("Falha ao iniciar Zydis");
    // Guarda só o comprimento por endereço. Os operandos são temporários por visita.
    std::map<u32,u8> decoded_lengths; std::set<u32> failed;
    std::set<std::pair<u32,std::string>> reported;
    auto site=[&](std::vector<Site>& dest,u32 a,std::string type,std::string detail) {if(reported.emplace(a,type).second) dest.push_back({a,std::move(type),std::move(detail)});};
    while((!pending.empty() || !vtables.empty()) && result.complete) {
        if(pending.empty()) { auto [va,source]=vtables.front(); vtables.pop_front(); auto prev=decoded_lengths.upper_bound(va); if(prev!=decoded_lengths.begin()){--prev;if(prev->first<va && u64(prev->first)+prev->second>va){result.rdata_candidates.push_back({va,"pointer_rejected","meio de instrucao "+hex(prev->first)});continue;}} seed(va,source); if(pending.empty()) continue; }
        u32 start=pending.front(); pending.pop_front(); auto& fn=result.functions.at(start); std::deque<u32> blocks{start};
        const bool weak = fn.sources.size()==1 && (fn.sources.contains("rdata_pointer") || fn.sources.contains("absolute_thunk") || fn.sources.begin()->starts_with("section_pointer:"));
        bool cut_function=false;
        while(!blocks.empty() && result.complete && !cut_function) {
            u32 a=blocks.front(); blocks.pop_front();
            while(result.complete) {
                if(a!=start && result.functions.contains(a)) { fn.direct_branches.insert(a); break; }
                if(fn.instructions.contains(a) || failed.contains(a)) break;
                auto bytes=pe.code_view(a); if(bytes.empty()) {site(result.external_branches,a,"fora_codigo","Fluxo saiu de seção executável com dados"); break;}
                if(padding(bytes) && !fn.sources.contains("observed_block")) {
                    site(result.discovery_cuts,a,bytes[0]?"padding_cc":"padding_zero",
                         "Corte em "+hex(start)+": sequência de pelo menos 16 bytes");
                    break;
                }
                if(result.instruction_count>=c.max_instructions) {result.complete=false; result.warnings.push_back("Limite de visitas a instruções atingido; análise parcial"); break;}
                Decoded d;
                if(!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,bytes.data(),bytes.size(),&d.ins,d.ops))) {
                    failed.insert(a);
                    site(result.decode_errors,a,"decode_error","Zydis não conseguiu decodificar");
                    break;
                }
                if(weak && suspect(d.ins.mnemonic)) {
                    site(result.discovery_cuts,a,"provavel_dado",
                         std::string(ZydisMnemonicGetString(d.ins.mnemonic))+" em semente "+hex(start)+" de tabela de ponteiros");
                    break;
                }
                if(fn.decoded_bytes+d.ins.length>c.max_function_bytes) {
                    result.warnings.push_back("Limite de bytes da função "+hex(start)+" atingido em "+hex(a));
                    site(result.discovery_cuts,a,"limite_funcao",hex(start));
                    cut_function=true;
                    break;
                }
                fn.decoded_bytes += d.ins.length;
                fn.zero_bytes += std::count(bytes.begin(),bytes.begin()+d.ins.length,0);
                if(decoded_lengths.try_emplace(a,d.ins.length).second) {
                    const char* m=ZydisMnemonicGetString(d.ins.mnemonic);
                    result.mnemonics[m?m:"desconhecido"]++;
                }
                ++result.instruction_count; fn.instructions.insert(a); u64 next64=u64(a)+d.ins.length; if(next64>0xffffffffu) break; u32 next=static_cast<u32>(next64);
                const auto cat=d.ins.meta.category;
                if(cat==ZYDIS_CATEGORY_CALL || cat==ZYDIS_CATEGORY_UNCOND_BR || cat==ZYDIS_CATEGORY_COND_BR) {
                    bool call=cat==ZYDIS_CATEGORY_CALL, conditional=cat==ZYDIS_CATEGORY_COND_BR;
                    if(auto target=direct_target(d,a)) {
                        if(call) {fn.direct_calls.insert(*target); if(pe.code(*target)) seed(*target,"direct_call"); else site(result.external_branches,a,"call_externo",hex(*target));}
                        else {fn.direct_branches.insert(*target); if(pe.code(*target)){if(result.block_mode)seed(*target,"direct_block");else blocks.push_back(*target);} else site(result.external_branches,a,"branch_externo",hex(*target));}
                    } else if(auto slot=absolute_slot(d,a); slot && iat.contains(*slot)) site(result.import_calls,a,call?"import_call":"import_jump",iat.at(*slot));
                    else {
                        bool resolved=false;
                        if(auto slot=absolute_slot(d,a);slot){if(auto rv=pe.rva(*slot);rv){if(auto t=pe.read32(*rv);t&&pe.code(*t)&&!padding(pe.code_view(*t))&&!ascii_pointer(*t)){
                            auto prev=decoded_lengths.upper_bound(*t);bool middle=false;if(prev!=decoded_lengths.begin()){--prev;middle=prev->first<*t&&u64(prev->first)+prev->second>*t;}
                            if(!middle){seed(*t,"absolute_thunk");site(result.jump_table_candidates,a,"absolute_thunk",hex(*slot)+" -> "+hex(*t));}
                            else site(result.rdata_candidates,*t,"pointer_rejected","thunk aponta para meio de instrucao");
                        }}}
                        if(!call&&!conditional&&d.ins.mnemonic==ZYDIS_MNEMONIC_JMP&&d.ins.operand_count_visible==1&&d.ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY){
                            const auto& m=d.ops[0].mem;
                            // Conservative contiguous pattern: CMP index, imm; JA default; JMP [index*4+table].
                            if(m.base==ZYDIS_REGISTER_NONE&&m.index!=ZYDIS_REGISTER_NONE&&m.scale==4&&m.disp.has_displacement&&d.ins.address_width==32&&(m.segment==ZYDIS_REGISTER_DS||m.segment==ZYDIS_REGISTER_NONE)){
                                // MSVC often compresses sparse switches using a byte
                                // lookup: CMP r,N; JA default; MOVZX r,[r+map]; JMP [r*4+table].
                                // The guard bounds reads from map; its maximum bounds table.
                                const auto site_it=fn.instructions.find(a);
                                if(std::distance(fn.instructions.begin(),site_it)>=3){
                                    auto p=site_it;
                                    const auto mov_va=*--p, ja_va=*--p, cmp_va=*--p;
                                    Decoded mov,ja,cmp;
                                    auto decode=[&](u32 va,Decoded& z){
                                        const auto v=pe.code_view(va);
                                        return !v.empty()&&ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,v.data(),v.size(),&z.ins,z.ops));
                                    };
                                    if(decode(mov_va,mov)&&decode(ja_va,ja)&&decode(cmp_va,cmp)&&
                                       cmp_va+cmp.ins.length==ja_va&&ja_va+ja.ins.length==mov_va&&mov_va+mov.ins.length==a&&
                                       cmp.ins.mnemonic==ZYDIS_MNEMONIC_CMP&&ja.ins.mnemonic==ZYDIS_MNEMONIC_JNBE&&
                                       mov.ins.mnemonic==ZYDIS_MNEMONIC_MOVZX&&cmp.ins.operand_count_visible==2&&
                                       cmp.ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&cmp.ops[0].size==32&&
                                       cmp.ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE&&cmp.ops[1].imm.value.u<4096&&
                                       mov.ins.operand_count_visible==2&&mov.ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&
                                       mov.ops[0].size==32&&mov.ops[0].reg.value==m.index&&
                                       mov.ops[1].type==ZYDIS_OPERAND_TYPE_MEMORY&&mov.ops[1].size==8&&
                                       mov.ins.address_width==32&&mov.ops[1].mem.base==cmp.ops[0].reg.value&&
                                       mov.ops[1].mem.index==ZYDIS_REGISTER_NONE&&mov.ops[1].mem.disp.has_displacement&&
                                       (mov.ops[1].mem.segment==ZYDIS_REGISTER_DS||mov.ops[1].mem.segment==ZYDIS_REGISTER_NONE)&&
                                       direct_target(ja,ja_va)){
                                        const auto count=static_cast<u32>(cmp.ops[1].imm.value.u)+1;
                                        const auto map_va=static_cast<u32>(mov.ops[1].mem.disp.value);
                                        const auto table=static_cast<u32>(m.disp.value);
                                        const auto map_rva=pe.rva(map_va),table_rva=pe.rva(table);
                                        std::vector<u32> targets;
                                        if(map_rva&&table_rva){
                                            const auto bytes=pe.view(*map_rva);
                                            if(bytes.size()>=count){
                                                const auto max_index=*std::max_element(bytes.begin(),bytes.begin()+count);
                                                if(pe.view(*table_rva).size()>=4ull*(unsigned(max_index)+1)){
                                                    for(unsigned i=0;i<=max_index;++i){
                                                        const auto t=pe.read32(*table_rva+4*i);
                                                        if(!t||!pe.code(*t)||padding(pe.code_view(*t))){targets.clear();break;}
                                                        targets.push_back(*t);
                                                    }
                                                }
                                            }
                                        }
                                        if(!targets.empty()){
                                            fn.switch_targets[a]=targets;
                                            for(auto t:targets){fn.direct_branches.insert(t);if(result.block_mode)seed(t,"switch_block");else blocks.push_back(t);}
                                            site(result.jump_table_candidates,a,"bounded_byte_switch",hex(table)+"; entradas="+std::to_string(targets.size()));
                                            resolved=true;
                                        }
                                    }
                                }
                                auto it=fn.instructions.find(a);
                                if(it!=fn.instructions.begin()){
                                    const auto ja_va=*--it;
                                    if(it!=fn.instructions.begin()){
                                        const auto cmp_va=*--it;
                                        Decoded cmp,ja;auto cb=pe.code_view(cmp_va),jb=pe.code_view(ja_va);
                                        if(ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,cb.data(),cb.size(),&cmp.ins,cmp.ops))&&
                                           ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,jb.data(),jb.size(),&ja.ins,ja.ops))&&
                                           cmp_va+cmp.ins.length==ja_va&&ja_va+ja.ins.length==a&&
                                           cmp.ins.mnemonic==ZYDIS_MNEMONIC_CMP&&ja.ins.mnemonic==ZYDIS_MNEMONIC_JNBE&&
                                           cmp.ins.operand_count_visible==2&&cmp.ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&
                                           cmp.ops[0].reg.value==m.index&&cmp.ops[0].size==32&&cmp.ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE&&
                                           cmp.ops[1].imm.value.u<4096&&direct_target(ja,ja_va)){
                                            const auto limit=static_cast<u32>(cmp.ops[1].imm.value.u);
                                            const auto table=static_cast<u32>(m.disp.value);
                                            auto rva=pe.rva(table);std::vector<u32> targets;
                                            if(rva&&pe.view(*rva).size()>=4ull*(limit+1)){
                                                for(u32 i=0;i<=limit;++i){auto t=pe.read32(*rva+4*i);if(!t||!pe.code(*t)){targets.clear();break;}targets.push_back(*t);}
                                            }
                                            if(!targets.empty()){
                                                fn.switch_targets[a]=targets;
                                                for(auto t:targets){fn.direct_branches.insert(t);if(result.block_mode)seed(t,"switch_block");else blocks.push_back(t);}
                                                site(result.jump_table_candidates,a,"bounded_switch",hex(table)+"; entradas="+std::to_string(targets.size()));
                                                resolved=true;
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        if(!resolved) site(result.unresolved,a,call?"indirect_call":"indirect_branch","Alvo depende do estado x86 ou transferência não relativa");
                        if(!resolved && !call && d.ins.operand_count_visible && d.ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY) {const auto& m=d.ops[0].mem; if(m.base==ZYDIS_REGISTER_NONE && m.index!=ZYDIS_REGISTER_NONE && m.scale==4 && m.disp.has_displacement && d.ins.address_width==32) site(result.jump_table_candidates,a,"jump_table_candidate",hex(static_cast<u32>(m.disp.value)));}
                    }
                    if(result.block_mode){
                        if((call||conditional)&&pe.code(next))seed(next,"fallthrough_block");
                        break;
                    }
                    if(!call && !conditional) break;
                } else if(cat==ZYDIS_CATEGORY_RET || cat==ZYDIS_CATEGORY_INTERRUPT || d.ins.mnemonic==ZYDIS_MNEMONIC_HLT || d.ins.mnemonic==ZYDIS_MNEMONIC_UD2 || d.ins.mnemonic==ZYDIS_MNEMONIC_SYSENTER || d.ins.mnemonic==ZYDIS_MNEMONIC_SYSCALL || d.ins.mnemonic==ZYDIS_MNEMONIC_SYSEXIT || d.ins.mnemonic==ZYDIS_MNEMONIC_SYSRET) break;
                a=next;
            }
        }
    }
    // As sementes são hipóteses. Detectar entradas que caem dentro de outra instrução.
    u64 previous_end=0; for(const auto& [a,length]:decoded_lengths) {if(u64(a)<previous_end) result.warnings.push_back("Decodificações sobrepostas em "+hex(a)); previous_end=std::max(previous_end,u64(a)+length);}
    return result;
}

// Decode audited extents and, when given the write exclusions, follow
// direct control flow through file-backed read-only executable sections.
Analysis discover_verified_blocks(const Pe& pe,const std::map<u32,u32>& blocks, const std::set<u32>& observed_entries,
                                  const std::vector<std::pair<u32,u64>>* excluded_ranges){
 Analysis a;a.block_mode=true;a.verified_only=true;
 ZydisDecoder decoder;
 if(!ZYAN_SUCCESS(ZydisDecoderInit(&decoder,ZYDIS_MACHINE_MODE_LEGACY_32,ZYDIS_STACK_WIDTH_32)))
  throw std::runtime_error("Zydis initialization failed");
 std::map<u32,u32> instruction_block;
 std::map<u32,u64> instruction_end;
 const auto overlaps = [&](u32 ip, u64 end) {
  const auto next = instruction_end.upper_bound(ip);
  return (next != instruction_end.begin() && std::prev(next)->second > ip &&
          std::prev(next)->first != ip) ||
         (next != instruction_end.end() && next->first < end);
 };
 auto entries=observed_entries;
 for(const auto& [start,size]:blocks){
  auto bytes=pe.code_view(start).first(size);
  Function fn;fn.sources.insert("verified_static_block");
  for(u32 off=0;off<size;){
   Decoded d;
   if(!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,bytes.data()+off,size-off,&d.ins,d.ops))||!d.ins.length||d.ins.length>size-off)
    throw std::runtime_error("Verified block decode failed at "+hex(start+off));
   const u32 ip=start+off;
   fn.instructions.insert(ip);
   instruction_block.try_emplace(ip,start);
   instruction_end.try_emplace(ip,u64(ip)+d.ins.length);
   const auto category=d.ins.meta.category;
   if(category==ZYDIS_CATEGORY_CALL || category==ZYDIS_CATEGORY_COND_BR ||
      category==ZYDIS_CATEGORY_UNCOND_BR){
    if(const auto target=direct_target(d,ip))entries.insert(*target);
    if(category==ZYDIS_CATEGORY_CALL || category==ZYDIS_CATEGORY_COND_BR)
     if(u64(ip)+d.ins.length<=0xffffffffull)entries.insert(ip+d.ins.length);
   }
   fn.decoded_bytes+=d.ins.length;
   fn.zero_bytes+=std::count(bytes.begin()+off,bytes.begin()+off+d.ins.length,0);
   const char* name=ZydisMnemonicGetString(d.ins.mnemonic);++a.mnemonics[name?name:"unknown"];
   ++a.instruction_count;off+=d.ins.length;
  }
  a.functions.emplace(start,std::move(fn));
 }
 if(excluded_ranges){
  std::vector<std::pair<u32,u64>> excluded;
  for(const auto& [start,end]:*excluded_ranges){
   if(!excluded.empty()&&start<=excluded.back().second)
    excluded.back().second=std::max(excluded.back().second,end);
   else excluded.emplace_back(start,end);
  }
  const auto readonly_view=[&](u32 ip) -> std::span<const u8> {
   const auto rva=pe.rva(ip);
   if(!rva)return {};
   for(const auto& section:pe.sections){
    const auto size=section.virtual_size?std::min(section.raw_size,section.virtual_size):section.raw_size;
    if(*rva<section.rva||u64(*rva)>=u64(section.rva)+size)continue;
    if(!section.executable()||section.name=="fixed"||(section.characteristics&0x80000000u))return {};
    const auto next=std::partition_point(excluded.begin(),excluded.end(),
      [ip](auto range){return range.second<=ip;});
    if(next!=excluded.end()&&next->first<=ip)return {};
    auto bytes=pe.code_view(ip);
    auto limit=std::min<std::size_t>(bytes.size(),size-(*rva-section.rva));
    if(next!=excluded.end())limit=std::min<std::size_t>(limit,next->first-ip);
    return bytes.first(limit);
   }
   return {};
  };
  if(pe.entry_rva)entries.insert(pe.image_base+pe.entry_rva);
  for(auto address:pe.exports)entries.insert(address);
  std::deque<u32> pending(entries.begin(),entries.end());
  std::size_t rejected_seeds = 0;
  while(!pending.empty()){
   const auto start=pending.front();pending.pop_front();
   if(instruction_block.contains(start))continue;
   if (readonly_view(start).empty()) continue;
   bool valid = true;
   u64 probe = start;
   for (unsigned count = 0; count < 8; ++count) {
    if (probe > 0xffffffffull) { valid = false; break; }
    const auto ip = static_cast<u32>(probe);
    if (instruction_block.contains(ip)) break;
    const auto bytes = readonly_view(ip);
    Decoded d;
    if (bytes.empty() || padding(bytes) ||
        !ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, bytes.data(), bytes.size(), &d.ins, d.ops)) ||
        overlaps(ip, probe + d.ins.length) || d.ins.mnemonic == ZYDIS_MNEMONIC_UD2) {
     valid = false;
     break;
    }
    probe += d.ins.length;
    if (d.ins.meta.category == ZYDIS_CATEGORY_RET ||
        d.ins.meta.category == ZYDIS_CATEGORY_UNCOND_BR) break;
   }
   if (!valid) {
    ++rejected_seeds;
    a.warnings.push_back("Rejected read-only AOT seed: " + hex(start));
    continue;
   }
   Function fn;
   fn.sources.insert("readonly_recursive");
   for(u64 cursor=start;cursor<=0xffffffffull;){
    const auto ip=static_cast<u32>(cursor);
    if(instruction_block.contains(ip))break;
    const auto bytes=readonly_view(ip);
    if(bytes.empty()||padding(bytes))break;
    Decoded d;
    if(!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,bytes.data(),bytes.size(),&d.ins,d.ops)))break;
    if(overlaps(ip,cursor+d.ins.length))break;
    instruction_end.emplace(ip,cursor+d.ins.length);
    if(++a.instruction_count>5000000)throw std::runtime_error("Read-only AOT discovery exceeded instruction budget");
    fn.instructions.insert(ip);
    instruction_block.emplace(ip,start);
    fn.decoded_bytes+=d.ins.length;
    fn.zero_bytes+=std::count(bytes.begin(),bytes.begin()+d.ins.length,0);
    const char* name=ZydisMnemonicGetString(d.ins.mnemonic);++a.mnemonics[name?name:"unknown"];
    cursor+=d.ins.length;
    const auto category=d.ins.meta.category;
    const auto enqueue=[&](u32 destination){
     if(entries.insert(destination).second)pending.push_back(destination);
    };
    if(category==ZYDIS_CATEGORY_CALL||category==ZYDIS_CATEGORY_COND_BR||category==ZYDIS_CATEGORY_UNCOND_BR){
     if(const auto target=direct_target(d,ip))enqueue(*target);
     if(category!=ZYDIS_CATEGORY_UNCOND_BR&&cursor<=0xffffffffull)enqueue(static_cast<u32>(cursor));
     break;
    }
    if(category==ZYDIS_CATEGORY_RET||category==ZYDIS_CATEGORY_INTERRUPT||
       d.ins.mnemonic==ZYDIS_MNEMONIC_HLT||d.ins.mnemonic==ZYDIS_MNEMONIC_UD2||
       d.ins.mnemonic==ZYDIS_MNEMONIC_SYSENTER||d.ins.mnemonic==ZYDIS_MNEMONIC_SYSCALL||
       d.ins.mnemonic==ZYDIS_MNEMONIC_SYSEXIT||d.ins.mnemonic==ZYDIS_MNEMONIC_SYSRET)break;
   }
   if(!fn.instructions.empty())a.functions.emplace(start,std::move(fn));
  }
  a.warnings.push_back("Rejected read-only AOT seeds: " + std::to_string(rejected_seeds));
 }
 // Unicorn translation blocks overlap when a branch enters an instruction
 // previously reached by fallthrough. Reuse only decoded, audited suffixes.
 for(auto entry:entries){
  const auto owner=instruction_block.find(entry);
  if(owner==instruction_block.end()||a.functions.contains(entry))continue;
  const auto& original=a.functions.at(owner->second);
  Function suffix;
  suffix.sources.insert("verified_static_suffix");
  suffix.instructions.insert(original.instructions.lower_bound(entry),original.instructions.end());
  suffix.decoded_bytes=u64(owner->second)+original.decoded_bytes-entry;
  const auto bytes=pe.code_view(entry).first(suffix.decoded_bytes);
  suffix.zero_bytes=std::count(bytes.begin(),bytes.end(),0);
  a.functions.emplace(entry,std::move(suffix));
 }
 if(!a.functions.contains(pe.image_base+pe.entry_rva))
  a.warnings.push_back("PE entry is outside verified static blocks; native startup must stop explicitly");
 return a;
}
}
