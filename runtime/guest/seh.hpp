#pragma once
#include "hle.hpp"
namespace cars::hle {
// Win32 wire layout, independent of host ABI. Do not reinterpret native CONTEXT.
struct SehSnapshot {
 std::array<std::uint8_t,80> record{};
 std::array<std::uint8_t,716> context{};
 std::vector<std::pair<u32,u32>> chain;
 bool valid_chain=false;
};
inline SehSnapshot snapshot_seh(const Runtime& rt,const X86Context& c,const CarsGuestFault& fault){
 SehSnapshot s;auto* r=s.record.data();auto* v=s.context.data();
 cars_store32(r,0,fault.code);cars_store32(r,4,fault.flags);cars_store32(r,12,fault.address);
 cars_store32(r,16,fault.parameter_count);
 for(unsigned i=0;i<fault.parameter_count&&i<15;++i)cars_store32(r,20+i*4,fault.parameters[i]);
 // CONTEXT_i386|CONTROL|INTEGER|FLOATING_POINT|EXTENDED_REGISTERS.
 // Segment selectors are the virtual flat Win32 profile, not host selectors.
 cars_store32(v,0,0x1002bu);
 cars_store32(v,28,c.x87_control);cars_store32(v,32,cars_x87_status(c));
 u32 tags=0;
 for(unsigned p=0;p<8;++p){
  unsigned tag=3;
  if(c.x87_used&(1u<<p)){
   const auto raw=cars_x87_raw(c.x87[p]);const auto exp=raw.exp&0x7fffu;
   tag=exp==0&&raw.sig==0?1:exp==0||exp==0x7fff||!(raw.sig>>63)?2:0;
  }tags|=tag<<(p*2);
 }
 cars_store32(v,36,tags);
 cars_store32(v,156,c.edi);cars_store32(v,160,c.esi);cars_store32(v,164,c.ebx);
 cars_store32(v,168,c.edx);cars_store32(v,172,c.ecx);cars_store32(v,176,c.eax);
 cars_store32(v,180,c.ebp);cars_store32(v,184,fault.address);cars_store32(v,188,0x1b);
 cars_store32(v,192,cars_flags(c));cars_store32(v,196,c.esp);cars_store32(v,200,0x23);
 auto* fx=v+204;cars_store_n(fx,0,c.x87_control,2);cars_store_n(fx,2,cars_x87_status(c),2);fx[4]=c.x87_used;
 cars_store32(fx,24,c.mxcsr);cars_store32(fx,28,0xffffu);
 for(unsigned i=0;i<8;++i){
  const unsigned p=(c.x87_top+i)&7;
  if(c.x87_used&(1u<<p)){
   const auto raw=cars_x87_raw(c.x87[p]);
   for(unsigned j=0;j<8;++j){v[56+i*10+j]=std::uint8_t(raw.sig>>(j*8));fx[32+i*16+j]=std::uint8_t(raw.sig>>(j*8));}
   cars_store_n(v,56+i*10+8,raw.exp,2);cars_store_n(fx,32+i*16+8,raw.exp,2);
  }
  for(unsigned j=0;j<4;++j)cars_store32(fx,160+i*16+j*4,c.xmm[i][j]);
 }
 if(!rt.base||!rt.mapped||!c.fs_base||!rt.mapped(c.fs_base,12))return s;
 u32 frame=cars_load32(rt.base,c.fs_base);
 const auto hi=cars_load32(rt.base,c.fs_base+4),lo=cars_load32(rt.base,c.fs_base+8);
 for(unsigned i=0;i<256;++i){
  if(frame==0xffffffffu){s.valid_chain=true;break;}
  if((frame&3u)||frame<lo||std::uint64_t(frame)+8>hi||!rt.mapped(frame,8))break;
  const auto next=cars_load32(rt.base,frame),handler=cars_load32(rt.base,frame+4);
  s.chain.emplace_back(frame,handler);
  if(next!=0xffffffffu&&next<=frame)break;
  frame=next;
 }
 return s;
}
}
