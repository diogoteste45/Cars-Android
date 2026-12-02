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

// Strict private AOT: retain only verified, file-backed .text blocks.
// Other sections and changed blocks are never decoded or added as seeds.
inline std::map<u32,u32> read_verified_text_blocks(const Pe& pe,const std::filesystem::path& file){
 std::ifstream in(file);std::string line;
 if(!std::getline(in,line)||line!="kind\tsource\ttarget\tsize_or_kind\tchanged\tsection")
  throw std::runtime_error("Invalid coverage TSV header");
 std::map<u32,u32> result;
 std::vector<std::pair<u32,u64>> changed_ranges;
 while(std::getline(in,line)){
  if(line.empty()||line[0]=='#')continue;
  std::istringstream row(line);std::string kind,section;u64 source=0,target=0,size=0,changed=0;
  if(!(row>>kind>>source>>target>>size>>changed)||source>0xffffffffull||target>0xffffffffull)
   throw std::runtime_error("Invalid coverage row");
  if(kind=="edge")continue;
  if(kind!="block"||!size||size>65536)throw std::runtime_error("Invalid coverage block");
  // Classification is based on PE metadata, not a supplied section name.
  auto rv=pe.rva(static_cast<u32>(source));if(!rv)throw std::runtime_error("Block outside PE");
  const Section* found=nullptr;
  for(const auto& s:pe.sections)if(*rv>=s.rva&&u64(*rv)<u64(s.rva)+s.raw_size){found=&s;break;}
  if(changed){
   changed_ranges.emplace_back(static_cast<u32>(source),source+size);
   continue;
  }
  if(!found||found->name!=".text"||!found->executable()||(found->characteristics&0x80000000u))continue;
  if(u64(*rv)+size>u64(found->rva)+found->raw_size||pe.code_view(static_cast<u32>(source)).size()<size)
   throw std::runtime_error("Verified block crosses file-backed .text boundary");
  auto [it,added]=result.emplace(static_cast<u32>(source),static_cast<u32>(size));
  if(!added&&it->second!=size)throw std::runtime_error("Conflicting verified block lengths");
 }
 // One changed observation invalidates every overlapping candidate, even
 // when another row describes its original file bytes.
 std::sort(changed_ranges.begin(),changed_ranges.end());
 auto changed=changed_ranges.begin();
 u64 changed_end=0;
 for(auto block=result.begin();block!=result.end();){
  const auto block_end=u64(block->first)+block->second;
  while(changed!=changed_ranges.end()&&changed->first<=block->first){
   changed_end=std::max(changed_end,changed->second);
   ++changed;
  }
  if(changed_end>block->first||(changed!=changed_ranges.end()&&changed->first<block_end))
   block=result.erase(block);
  else ++block;
 }
 if(result.empty())throw std::runtime_error("No verified read-only .text blocks");
 return result;
}
}
