#pragma once
// Optional bulk prefixes for verified scalar loops. A private emitter must
// prove the loop shape and register liveness before inserting these calls.
// The final iteration always runs in the original AOT block.
#include <algorithm>
#include <cstdint>
#include <cstring>
namespace cars::byte_loops {
using Word=std::uint32_t;
inline bool fixed(const X86Context& c,Word address,Word bytes){
 if(!c.dispatch||!bytes)return false;
 const auto end=std::uint64_t(address)+bytes;
 for(const auto& [lo,hi]:c.dispatch->permanent)
  if(address>=lo&&end<=hi)return true;
 return false;
}
// Leave one scalar iteration for flags and live registers. Reject any
// destination alias with the control fields, executable code or a mapping edge.
inline Word fill_prefix(X86Context& c,std::uint8_t* base,Word object,Word index,
                        Word countOffset,Word dataOffset,Word valueOffset){
 const Word last=std::max({countOffset,dataOffset,valueOffset});
 if(c.observe_icall||last>4092||!fixed(c,object,last+4))return 0;
 const Word count=cars_load32(base,object+countOffset);
 if(index>=count||count-index<8)return 0;
 const auto dst=std::uint64_t(cars_load32(base,object+dataOffset))+std::uint64_t(index)*4;
 const Word n=std::min(4096u,count-index-1);
 const auto end=dst+4*n;
 if(end>0x100000000ull||!fixed(c,Word(dst),4*n)||
    (dst<std::uint64_t(object)+last+4&&end>object))return 0;
 for(const auto& [lo,hi]:c.dispatch->executable)if(dst<hi&&end>lo)return 0;
 const Word value=cars_load32(base,object+valueOffset);
 if(value==(value&255u)*0x01010101u)std::memset(base+dst,value&255u,4*n);
 else for(Word i=0;i<n;++i)std::memcpy(base+dst+4*i,&value,4);
 return n;
}
// Consume only matching, nonzero bytes. Leave mismatches, locale-specific
// folding and string terminators to the scalar code. Never cross a page.
inline Word equal_prefix(const X86Context& c,const std::uint8_t* base,Word a,Word b){
 const auto n=std::min({256u,4096u-(a&4095u),4096u-(b&4095u)});
 if(c.observe_icall||!fixed(c,a,n)||!fixed(c,b,n))return 0;
 Word i=0;
 while(i+1<n&&base[a+i]!=0&&base[a+i]==base[b+i])++i;
 return i;
}
// For verified byte comparisons with ASCII-only case folding. Keep the
// first unequal pair, NUL or page boundary for the original code. CL holds
// the folding mask of the last differently cased left operand.
inline Word ascii_prefix(X86Context& c,const std::uint8_t* base,Word left,Word right){
 if(c.observe_icall||c.observe_edge||c.observe_thunk||!c.dispatch)return 0;
 const auto n=std::min({256u,4096u-(left&4095u),4096u-(right&4095u)});
 auto readable=[&](Word p){
  return fixed(c,p,n)||(c.memory_mapped&&c.memory_mapped(c.memory_user,p,n));
 };
 if(n<2||!readable(left)||!readable(right))return 0;
 Word i=0;
 for(;i+1<n;++i){
  const Word a=base[left+i],b=base[right+i];
  if(a==0)break;
  if(a==b)continue;
  if((a^b)!=32u||((a|32u)-'a')>=26u)break;
  c.ecx=(c.ecx&~255u)|((a&32u)?0u:32u);
 }
 return i;
}
// Forward byte loop with source, destination and remaining count in
// independent frame slots. Exclude aliases with the slots and executable
// destinations. For short-distance matches use forward LZ-style expansion.
inline Word copy_prefix(X86Context& c,std::uint8_t* base,Word src_slot,Word dst_slot,Word len_slot){
 if(c.observe_icall||!fixed(c,src_slot,4)||!fixed(c,dst_slot,4)||!fixed(c,len_slot,4))return 0;
 const Word count=cars_load32(base,len_slot);
 if(count<8)return 0;
 const Word n=std::min(4096u,count-1),src=cars_load32(base,src_slot),dst=cars_load32(base,dst_slot);
 if(!fixed(c,src,n)||!fixed(c,dst,n))return 0;
 auto intersects=[](Word x,Word nx,Word y,Word ny){
  return std::uint64_t(x)<std::uint64_t(y)+ny&&std::uint64_t(y)<std::uint64_t(x)+nx;
 };
 if(intersects(src_slot,4,dst_slot,4)||intersects(src_slot,4,len_slot,4)||intersects(dst_slot,4,len_slot,4))return 0;
 for(const auto slot:{src_slot,dst_slot,len_slot})
  if(intersects(slot,4,src,n)||intersects(slot,4,dst,n))return 0;
 for(const auto& [lo,hi]:c.dispatch->executable){
  if(dst<hi&&std::uint64_t(dst)+n>lo)return 0;
  for(auto slot:{src_slot,dst_slot,len_slot})if(slot<hi&&std::uint64_t(slot)+4>lo)return 0;
 }
 if(dst>src&&dst-src<n){
  Word done=dst-src;
  std::memcpy(base+dst,base+src,done);
  while(done<n){
   const auto part=std::min(done,n-done);
   std::memcpy(base+dst+done,base+dst,part);
   done+=part;
  }
 }else std::memmove(base+dst,base+src,n);
 cars_store32(base,src_slot,src+n);
 cars_store32(base,dst_slot,dst+n);
 cars_store32(base,len_slot,count-n);
 return n;
}
}
