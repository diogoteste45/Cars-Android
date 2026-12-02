#include "fixture.hpp"
#include "cars/analysis.hpp"
#include "cars/coverage.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sstream>
void check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
int main(){try {
    auto initial=fixture::make();initial[0x608]=0x30;initial[0x609]=0x10;initial[0x60a]=0x40;initial[0x60b]=0;auto p=cars::Pe::parse(initial);cars::Config c;c.pdata_rva12=true;c.functions_rva={0x1070};auto a=cars::discover(p,c);
    for(auto [address,source]:std::initializer_list<std::pair<cars::u32,const char*>>{{0x401000,"entry_point"},{0x401020,"direct_call"},{0x401030,"rdata_pointer"},{0x401040,"relocation_HIGHLOW"},{0x401050,"export"},{0x401060,"pdata_rva12"},{0x401070,"toml_rva"}})check(a.functions.contains(address)&&a.functions.at(address).sources.contains(source),source);
    check(a.import_calls.size()==1,"CALL IAT");check(a.unresolved.size()==2,"indiretos");check(a.jump_table_candidates.size()==1,"jump table");check(a.functions.at(0x401000).instructions.contains(0x401010),"branch condicional");
    auto isolated=fixture::make();
    isolated[0x610]=0x80; isolated[0x611]=0x10; isolated[0x612]=0x40; isolated[0x613]=0;
    isolated[0x480]=0xc3;
    auto weak=cars::discover(cars::Pe::parse(isolated),c);
    check(!weak.functions.contains(0x401080),"ponteiro isolado não deve iniciar análise");
    check(std::any_of(weak.rdata_candidates.begin(),weak.rdata_candidates.end(),[](const auto& s){return s.address==0x401080;}),"ponteiro isolado reportado");
    auto explicit_config=c;
    explicit_config.scan_rdata=false;
    explicit_config.function_pointer_ranges_va={{0x402010,0x402014}};
    auto explicit_result=cars::discover(cars::Pe::parse(isolated),explicit_config);
    check(explicit_result.functions.contains(0x401080)&&explicit_result.functions.at(0x401080).sources.contains("explicit_function_pointer_range"),"explicit initializer table");
    auto invalid_config=explicit_config;
    invalid_config.function_pointer_ranges_va={{0x401000,0x401004}};
    bool rejected=false;
    try { (void)cars::discover(cars::Pe::parse(isolated),invalid_config); } catch(const std::runtime_error&) { rejected=true; }
    check(rejected,"reject executable pointer table range");
    auto switch_fixture=fixture::make();
    const unsigned char switch_code[]={0x83,0xf8,0x01,0x77,0x07,0xff,0x24,0x85,0x20,0x20,0x40,0x00,0xc3};
    std::copy(std::begin(switch_code),std::end(switch_code),switch_fixture.begin()+0x480);
    const auto put_switch=[&](std::size_t pos,cars::u32 va){for(unsigned j=0;j<4;++j)switch_fixture[pos+j]=cars::u8(va>>(8*j));};
    put_switch(0x620,0x4010a0);put_switch(0x624,0x4010b0);
    switch_fixture[0x4a0]=0xc3;switch_fixture[0x4b0]=0xc3;
    auto switch_config=c;switch_config.scan_rdata=false;switch_config.functions_va.push_back(0x401080);
    auto sw=cars::discover(cars::Pe::parse(switch_fixture),switch_config);
    const auto& sf=sw.functions.at(0x401080);
    check(sf.switch_targets.at(0x401085)==std::vector<cars::u32>{0x4010a0,0x4010b0},"limites de switch CMP/JA");
    check(sf.instructions.contains(0x4010a0)&&sf.instructions.contains(0x4010b0),"blocos internos de switch");
    // Sparse switch: byte table maps four input cases onto two dword entries.
    auto compressed=fixture::make();
    const unsigned char compressed_code[]={0x83,0xf8,0x03,0x77,0x0d,0x0f,0xb6,0x80,0x30,0x20,0x40,0x00,0xff,0x24,0x85,0x20,0x20,0x40,0x00,0xc3};
    // JA skips both lookup and indexed branch (next IP 0x401085 + 14).
    auto code=std::vector<unsigned char>(std::begin(compressed_code),std::end(compressed_code));code[4]=14;
    std::copy(code.begin(),code.end(),compressed.begin()+0x480);
    const auto put_compressed=[&](std::size_t p,cars::u32 va){for(unsigned j=0;j<4;++j)compressed[p+j]=cars::u8(va>>(8*j));};
    put_compressed(0x620,0x4010a0);put_compressed(0x624,0x4010b0);
    compressed[0x630]=0;compressed[0x631]=1;compressed[0x632]=1;compressed[0x633]=0;
    compressed[0x4a0]=0xc3;compressed[0x4b0]=0xc3;
    auto cs=cars::discover(cars::Pe::parse(compressed),switch_config);
    check(cs.functions.at(0x401080).switch_targets.at(0x40108c)==std::vector<cars::u32>{0x4010a0,0x4010b0},"bounded compressed byte switch");
    auto tables=fixture::make();
    // Two aligned executable addresses in a non-.rdata section.
    const auto put=[&](std::size_t pos,cars::u32 va){for(unsigned j=0;j<4;++j) tables[pos+j]=cars::u8(va>>(8*j));};
    put(0xa40,0x401080); put(0xa44,0x401090); put(0xa48,0x4010a0);
    tables[0x480]=0xc3; tables[0x490]=0xc3;
    tables[0x4a0]=0x55; tables[0x4a1]=0x8b; tables[0x4a2]=0xec; tables[0x4a3]=0xc3;
    auto all=c; all.scan_all_pointer_tables=true;
    auto found=cars::discover(cars::Pe::parse(tables),all);
    for(auto va:{0x401080u,0x401090u,0x4010a0u})
        check(found.functions.contains(va)&&found.functions.at(va).sources.contains("section_pointer:.pdata"),"tabela em outra seção");
    check(found.pointer_table_targets.at(".pdata")==3,"contagem por seção");
    auto padding_fixture = fixture::make();
    std::fill_n(padding_fixture.begin()+0x480, 16, 0);
    std::fill_n(padding_fixture.begin()+0x490, 16, 0xcc);
    cars::Config padding_config;
    padding_config.functions_rva = {0x1080, 0x1090};
    auto padding = cars::discover(cars::Pe::parse(std::move(padding_fixture)), padding_config);
    for(auto [address, kind]:std::initializer_list<std::pair<cars::u32,const char*>>{{0x401080,"padding_zero"},{0x401090,"padding_cc"}}) {
        check(padding.functions.at(address).instructions.empty(),"padding não é instrução");
        check(std::any_of(padding.discovery_cuts.begin(),padding.discovery_cuts.end(),
            [&](const auto& item){return item.address==address && item.type==kind;}),"corte registrado");
    }
    const auto coverage_file=std::filesystem::path("fixture-coverage.tsv");
    {std::ofstream f(coverage_file);f<<"kind\tsource\ttarget\tsize_or_kind\tchanged\tsection\n";
      f<<"block\t"<<0x401000<<"\t0\t1\t0\t.text\nblock\t"<<0x401020<<"\t0\t1\t0\t.text\nedge\t"<<0x401000<<'\t'<<0x401020<<"\t1\t0\t-\n";}
    auto coverage_config=c;coverage_config.coverage_seeds=cars::read_coverage(p,coverage_file);
    auto block_result=cars::discover(p,coverage_config);
    check(block_result.block_mode&&block_result.functions.at(0x401020).sources.contains("observed_block"),"coverage block entry");
    {std::ofstream f(coverage_file,std::ios::app);f<<"block\t"<<0x401020<<"\t0\t1\t1\t.text\n";}
    bool changed_rejected=false;
    try{(void)cars::read_coverage(p,coverage_file);}catch(const std::runtime_error&){changed_rejected=true;}
    check(changed_rejected,"changed code must stop coverage ingest");
    {std::ofstream f(coverage_file);f<<"kind\tsource\ttarget\tsize_or_kind\tchanged\tsection\n";
      f<<"block\t"<<0x401000<<"\t0\t5\t0\t.text\n"
       <<"block\t"<<0x401003<<"\t0\t1\t1\t.text\n"
       <<"block\t"<<0x401020<<"\t0\t1\t0\t.text\n"
       <<"block\t"<<0x402000<<"\t0\t1\t0\t.text\n";}
    const auto verified=cars::read_verified_blocks(p,coverage_file);
    check(verified.size()==1&&verified.contains(0x401020),"strict AOT excludes changed overlaps and uses PE section metadata");
    const auto strict=cars::discover_verified_blocks(p,verified);
    check(strict.block_mode&&strict.functions.size()==1&&strict.instruction_count==1,
          "strict AOT only decodes listed block bytes");
    const auto audit_file=std::filesystem::path("fixture-writes.tsv");
    {std::ofstream f(audit_file);f<<"sequence\twriter_eip\tstart\tend_exclusive\tsize\tvalue_low64\tsection\tlater_verified_block_overlap\tlater_blocked_block_overlap\n"
      <<"1\t0x401000\t0x401020\t0x401021\t1\t0\t.text\t0\t0\n";}
    {std::ofstream f(coverage_file);f<<"kind\tsource\ttarget\tsize_or_kind\tchanged\tsection\n"
      <<"block\t"<<0x401000<<"\t0\t5\t0\t.text\n"
      <<"block\t"<<0x401020<<"\t0\t1\t0\t.text\n"
      <<"block\t"<<0x401000<<"\t0\t11\t0\t.text\n";}
    auto writable=p;
    writable.sections.front().characteristics|=0x80000000u;
    const auto audited=cars::read_verified_blocks(writable,coverage_file,audit_file);
    check(audited.size()==1&&audited.at(0x401000)==11,
          "audited AOT admits RWX only outside recorded writes");
    const auto generation_log=std::filesystem::path("fixture-dynamic.tsv");
    {std::ofstream f(generation_log);f<<"start\tend_exclusive\tfnv1a64\n"
      <<0x401005<<'\t'<<0x401006<<"\t42\n";}
    const auto filtered=cars::read_verified_blocks(writable,coverage_file,audit_file,nullptr,nullptr,generation_log);
    check(filtered.size()==1&&filtered.at(0x401000)==5,
          "a dynamic generation excludes an overlapping candidate, retaining the disjoint extent");
    auto suffix_bytes=fixture::make();
    suffix_bytes[0x400]=0xeb; suffix_bytes[0x401]=0x1f;
    suffix_bytes[0x420]=0x90; suffix_bytes[0x421]=0xc3;
    const auto suffixes=cars::discover_verified_blocks(cars::Pe::parse(suffix_bytes),
                                                      {{0x401000,2},{0x401020,2}});
    check(suffixes.functions.at(0x401021).instructions==std::set<cars::u32>{0x401021},
          "direct target inside verified block receives a suffix");
    auto closure_bytes=fixture::make();
    closure_bytes[0x400]=0x74; closure_bytes[0x401]=0x1e; // jz 0x401020
    closure_bytes[0x402]=0x90; closure_bytes[0x403]=0xc3;
    const auto closure_pe=cars::Pe::parse(closure_bytes);
    const std::vector<std::pair<cars::u32,cars::u64>> exclusions{{0x401020,0x401021}};
    // A runtime-observed return can identify a continuation after an
    // indirect transfer that static descent cannot infer from the callee.
    const std::set<cars::u32> observed_returns{0x401030};
    const auto closure=cars::discover_verified_blocks(closure_pe,{{0x401000,2}},observed_returns,&exclusions);
    check(closure.functions.at(0x401030).sources.contains("readonly_recursive"),
          "an observed return seeds a previously uncovered read-only continuation");
    check(closure.functions.at(0x401002).instructions==std::set<cars::u32>{0x401002,0x401003},
          "read-only conditional fallthrough can be discovered without a coverage row");
    check(!closure.functions.contains(0x401020),"write exclusion blocks static descent");
    auto writable_closure=closure_pe;
    writable_closure.sections.front().characteristics|=0x80000000u;
    const auto closed=cars::discover_verified_blocks(writable_closure,{{0x401000,2}},observed_returns,&exclusions);
    check(!closed.functions.contains(0x401030),"an observed return alone cannot admit writable bytes");
    check(!closed.functions.contains(0x401002),"writable executable fallthrough requires evidence");
    c.max_instructions=1;check(!cars::discover(p,c).complete,"limite de visitas");
    const auto config=std::filesystem::path("fixture-config.toml");{std::ofstream f(config);f<<"[discovery]\nfunctions_va=[0x401020]\nfunction_pointer_ranges_va=[[0x402010,0x402014]]\nscan_rdata=false\nmax_instructions=100\n";}auto t=cars::read_config(config);check(t.functions_va==std::vector<cars::u32>{0x401020}&&!t.scan_rdata&&t.function_pointer_ranges_va.size()==1&&t.function_pointer_ranges_va[0][0]==0x402010,"TOML");
    cars::write_report(p,a,"fixture-report.json");
    auto write_fixture = fixture::make();
    // mov dword ptr [0x401020], 0; ret. Apenas para auditoria estática.
    constexpr unsigned char write_code[]{0xc7, 0x05, 0x20, 0x10, 0x40, 0, 0, 0, 0, 0, 0xc3};
    for (std::size_t i = 0; i < sizeof(write_code); ++i) write_fixture[0x480 + i] = write_code[i];
    auto modified = cars::Pe::parse(std::move(write_fixture));
    cars::Config audit_config;
    audit_config.functions_rva = {0x1080};
    cars::write_report(modified, cars::discover(modified, audit_config), "fixture-secoes.json");
    std::ifstream evidence("fixture-secoes.json");
    std::ostringstream buffer;
    buffer << evidence.rdbuf();
    const auto json = buffer.str();
    check(json.find("\"absolute_writes_from_same_section\":1") != std::string::npos,
        "escrita absoluta na seção executável");
    check(json.find("\"site\":\"0x00401080\",\"target\":\"0x00401020\"") != std::string::npos,
        "endereço de origem e alvo da escrita");std::cout<<"Descoberta e relatório aprovados\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
