#pragma once
#include "cars/pe.hpp"
#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
namespace cars {
// Only verified, file-backed block entries are admitted. No missing-edge
// diagnostic alone is proof that a block is immutable or executable.
inline std::vector<u32> read_coverage(const Pe& pe,const std::filesystem::path& file){
 std::ifstream in(file);
 std::string line;
 if(!std::getline(in,line)||line!="kind\tsource\ttarget\tsize_or_kind\tchanged\tsection")
  throw std::runtime_error("Invalid coverage TSV header");
 std::set<u32> blocks, targets;
 while(std::getline(in,line)){
  if(line.empty()||line[0]=='#')continue;
  std::istringstream row(line);std::string kind,section;
  u64 source=0,target=0,size=0,changed=0;
  if(!(row>>kind>>source>>target>>size>>changed)||source>0xffffffffull||target>0xffffffffull)
   throw std::runtime_error("Invalid coverage row");
  if(changed)throw std::runtime_error("Dynamic or unbacked code in coverage at "+hex(static_cast<u32>(source)));
  if(kind=="block"){
   if(!size||size>65536||pe.code_view(static_cast<u32>(source)).size()<size)
    throw std::runtime_error("Coverage block not file-backed at "+hex(static_cast<u32>(source)));
   blocks.insert(static_cast<u32>(source));
  }else if(kind=="edge"){
   if(size<1||size>3)throw std::runtime_error("Unknown indirect transfer kind");
   if(pe.code(static_cast<u32>(target)))targets.insert(static_cast<u32>(target));
  }else throw std::runtime_error("Unknown coverage row");
 }
 if(blocks.empty())throw std::runtime_error("Coverage has no verified blocks");
 for(auto target:targets)if(!blocks.contains(target))
  throw std::runtime_error("Indirect target lacks verified block: "+hex(target));
 return {blocks.begin(),blocks.end()};
}

// The audit summary contains write ranges, never guest instructions.
inline std::vector<std::pair<u32,u64>> read_executable_writes(const std::filesystem::path& file){
 std::ifstream in(file);
 std::string line;
 const std::string raw_header="kind\tsequence\twriter_eip\tstart\tend_exclusive\tsize\tvalue_low64\tsection";
 const std::string summary_header="sequence\twriter_eip\tstart\tend_exclusive\tsize\tvalue_low64\tsection\tlater_verified_block_overlap\tlater_blocked_block_overlap";
 if(!std::getline(in,line)||(line!=raw_header&&line!=summary_header))
  throw std::runtime_error("Invalid executable write audit header");
 const bool raw=line==raw_header;
 std::vector<std::pair<u32,u64>> writes;
 while(std::getline(in,line)){
  if(line.empty())continue;
  std::istringstream row(line);
  if(raw){
   std::string kind;
   row>>kind;
   if(kind=="block")continue;
   if(kind!="write"&&kind!="blocked")throw std::runtime_error("Invalid executable write audit record");
  }
  u64 sequence=0,writer=0,start=0,end=0,size=0;
  row>>sequence;
  if(raw)row>>writer>>start>>end;
  else row>>std::hex>>writer>>start>>end>>std::dec;
  if(!(row>>size)||start>0xffffffffull||end>0x100000000ull||end<=start||end-start!=size)
   throw std::runtime_error("Invalid executable write audit range");
  writes.emplace_back(static_cast<u32>(start),end);
 }
 if(in.bad())throw std::runtime_error("Could not read complete executable write audit");
 return writes;
}

inline std::vector<std::pair<u32,u64>> read_dynamic_generation_ranges(const std::filesystem::path& file){
 std::ifstream in(file);
 std::string line;
 if(!std::getline(in,line)||line!="start\tend_exclusive\tfnv1a64")
  throw std::runtime_error("Invalid dynamic generation log");
 std::vector<std::pair<u32,u64>> ranges;
 while(std::getline(in,line)){
  std::istringstream row(line);
  u64 start=0,end=0,hash=0;
  if(!(row>>start>>end>>hash)||start>=end||end>0x100000000ull)
   throw std::runtime_error("Invalid diagnostic region range");
  ranges.emplace_back(static_cast<u32>(start),end);
 }
 if(in.bad())throw std::runtime_error("Could not read dynamic generation log");
 return ranges;
}

// changed=0 records the collector byte comparison. An independent write
// audit permits verified file-backed blocks outside read-only .text.
inline std::map<u32,u32> read_verified_blocks(
 const Pe& pe,const std::filesystem::path& file,const std::filesystem::path& audit={},
 std::set<u32>* observed_entries=nullptr,
 std::vector<std::pair<u32,u64>>* excluded_ranges=nullptr,
 const std::filesystem::path& dynamic_generations={}){
 const bool audited=!audit.empty();
 std::ifstream in(file);std::string line;
 if(!std::getline(in,line)||line!="kind\tsource\ttarget\tsize_or_kind\tchanged\tsection")
  throw std::runtime_error("Invalid coverage TSV header");
 std::vector<std::pair<u32,u32>> candidates;
 auto changed_ranges=audited?read_executable_writes(audit):std::vector<std::pair<u32,u64>>{};
 if(!dynamic_generations.empty()){
  const auto dynamic=read_dynamic_generation_ranges(dynamic_generations);
  changed_ranges.insert(changed_ranges.end(),dynamic.begin(),dynamic.end());
 }
 while(std::getline(in,line)){
  if(line.empty()||line[0]=='#')continue;
  std::istringstream row(line);std::string kind,section;u64 source=0,target=0,size=0,changed=0;
  if(!(row>>kind>>source>>target>>size>>changed)||source>0xffffffffull||target>0xffffffffull)
   throw std::runtime_error("Invalid coverage row");
  if(kind=="edge"){
   if(observed_entries&&size>=1&&size<=3&&!changed)observed_entries->insert(static_cast<u32>(target));
   continue;
  }
  if(kind!="block"||!size||size>65536)throw std::runtime_error("Invalid coverage block");
  // Classification is based on PE metadata, not a supplied section name.
  auto rv=pe.rva(static_cast<u32>(source));if(!rv)throw std::runtime_error("Block outside PE");
  const Section* found=nullptr;
  for(const auto& s:pe.sections)if(*rv>=s.rva&&u64(*rv)<u64(s.rva)+s.raw_size){found=&s;break;}
  if(changed){
   changed_ranges.emplace_back(static_cast<u32>(source),source+size);
   continue;
  }
  if(!found||!found->executable()||found->name=="fixed")continue;
  if(!audited&&(found->name!=".text"||(found->characteristics&0x80000000u)))continue;
  if(u64(*rv)+size>u64(found->rva)+found->raw_size||pe.code_view(static_cast<u32>(source)).size()<size)
   throw std::runtime_error("Verified block crosses file-backed section boundary");
  candidates.emplace_back(static_cast<u32>(source),static_cast<u32>(size));
 }
 // One changed observation invalidates every overlapping candidate, even
 // when another row describes its original file bytes.
 std::sort(changed_ranges.begin(),changed_ranges.end());
 std::sort(candidates.begin(),candidates.end());
 std::map<u32,u32> result;
 auto changed=changed_ranges.begin();
 u64 changed_end=0;
 for(const auto& [start,size]:candidates){
  const auto block_end=u64(start)+size;
  while(changed!=changed_ranges.end()&&changed->first<=start){
   changed_end=std::max(changed_end,changed->second);
   ++changed;
  }
  if(changed_end>start||(changed!=changed_ranges.end()&&changed->first<block_end))continue;
  result[start]=size; // ascending lengths retain the longest valid observation
 }
 if(excluded_ranges)*excluded_ranges=std::move(changed_ranges);
 if(result.empty()&&!excluded_ranges)throw std::runtime_error("No verified static blocks");
 return result;
}
}
