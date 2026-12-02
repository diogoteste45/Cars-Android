#pragma once
#include "cars/pe.hpp"
#include <fstream>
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
}
