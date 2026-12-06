#pragma once
#include "cars/pe.hpp"
#include <map>
#include <set>
namespace cars {
struct Config {
    std::vector<u32> functions_va, functions_rva, coverage_seeds;
    // Explicit half-open VA ranges of 32-bit function pointers (e.g. CRT initializers).
    std::vector<std::array<u32,2>> function_pointer_ranges_va;
    bool scan_rdata=true, scan_relocations=true, pdata_rva12=false, scan_all_pointer_tables=false;
    u32 max_instructions=1000000, max_function_bytes=65536;
};
Config read_config(const std::filesystem::path& path);
struct Function { u64 decoded_bytes{}, zero_bytes{}; std::set<std::string> sources; std::set<u32> instructions, direct_calls, direct_branches; std::map<u32,std::vector<u32>> switch_targets; };
struct Site { u32 address{}; std::string type, detail; };
struct Analysis {
    std::map<u32,Function> functions;
    std::vector<Site> unresolved, decode_errors, jump_table_candidates, import_calls, external_branches, rdata_candidates, discovery_cuts;
    std::map<std::string,u64> mnemonics, pointer_table_targets;
    std::vector<std::string> warnings;
    u64 instruction_count{};
    bool complete=true, block_mode=false, verified_only=false;
};
Analysis discover(const Pe& pe,const Config& config);
Analysis discover_verified_blocks(const Pe& pe,const std::map<u32,u32>& blocks, const std::set<u32>& observed_entries={},
                                  const std::vector<std::pair<u32,u64>>* excluded_ranges=nullptr);
void write_report(const Pe& pe,const Analysis& a,const std::filesystem::path& path);
}
