// General PE32 CPU backend. Executes original guest instructions, not patches.
// The only host transitions are the existing Win32/COM HLE entry points.
#pragma once
#include "hle.hpp"
#include <unicorn/unicorn.h>
#include <unicorn/x86.h>
#include <algorithm>
#include <cstring>
#include <limits>

namespace cars::hle {
class UnicornCpu {
 uc_engine* uc=nullptr;
 uc_hook hook{}, fault_hook{};
 std::uint64_t bad_addr=0;int bad_size=0;uc_mem_type bad_type=UC_MEM_READ_UNMAPPED;bool bad_access=false;
 Runtime& rt;
 const GuestSpace& gs;
 u32 stop=0, end;
 static constexpr u32 api_first=0x7f000000,api_size=0x100000;
 static constexpr u32 gdt=0x7de00000;
 static constexpr std::size_t quantum=100000;
 void check(uc_err err,const char* op){if(err!=UC_ERR_OK)throw std::runtime_error(std::string("Unicorn ")+op+": "+uc_strerror(err));}
 template<class T> void wr(int reg,const T& v){check(uc_reg_write(uc,reg,&v),"reg_write");}
 template<class T> void rd(int reg,T& v){check(uc_reg_read(uc,reg,&v),"reg_read");}
 static void on_api(uc_engine* u,std::uint64_t addr,std::uint32_t,void* data){
  auto& self=*static_cast<UnicornCpu*>(data);self.stop=static_cast<u32>(addr);uc_emu_stop(u);
 }
 static bool on_fault(uc_engine*,uc_mem_type type,std::uint64_t addr,int size,std::int64_t,void* data){
  auto& self=*static_cast<UnicornCpu*>(data);self.bad_addr=addr;self.bad_size=size;self.bad_type=type;self.bad_access=true;
  return false; // never map an invalid access or skip the fault
 }
 static std::uint64_t desc(u32 base,u32 limit,unsigned access,unsigned flags){
  return (limit&0xffffull)|((std::uint64_t(base)&0xffffffull)<<16)|(std::uint64_t(access)<<40)|
   (std::uint64_t((limit>>16)&15)<<48)|(std::uint64_t(flags&15)<<52)|(std::uint64_t(base>>24)<<56);
 }
 void segments(u32 teb){
  std::array<std::uint64_t,4> entries{0,desc(0,0xfffff,0x9b,0xc),desc(0,0xfffff,0x93,0xc),desc(teb,0xfff,0x93,4)};
  check(uc_mem_map(uc,gdt,4096,UC_PROT_READ|UC_PROT_WRITE),"GDT map");
  check(uc_mem_write(uc,gdt,entries.data(),sizeof(entries)),"GDT write");
  uc_x86_mmr gdtr{};gdtr.base=gdt;gdtr.limit=sizeof(entries)-1;wr(UC_X86_REG_GDTR,gdtr);
  const u32 code=8,data=16,fs=24;wr(UC_X86_REG_CS,code);wr(UC_X86_REG_DS,data);wr(UC_X86_REG_ES,data);wr(UC_X86_REG_SS,data);wr(UC_X86_REG_FS,fs);
 }
 void load(X86Context& c){
  wr(UC_X86_REG_EAX,c.eax);wr(UC_X86_REG_EBX,c.ebx);wr(UC_X86_REG_ECX,c.ecx);wr(UC_X86_REG_EDX,c.edx);
  wr(UC_X86_REG_ESI,c.esi);wr(UC_X86_REG_EDI,c.edi);wr(UC_X86_REG_EBP,c.ebp);wr(UC_X86_REG_ESP,c.esp);
  const auto flags=cars_flags(c);wr(UC_X86_REG_EFLAGS,flags);
  wr(UC_X86_REG_FPCW,c.x87_control);const auto status=cars_x87_status(c);wr(UC_X86_REG_FPSW,status);
  std::uint16_t tags=0;for(unsigned i=0;i<8;++i){if(!(c.x87_used&(1u<<i)))tags|=std::uint16_t(3u<<(i*2));else{
    const auto raw=cars_x87_raw(c.x87[i]);alignas(8) std::array<std::uint8_t,10> v{};std::memcpy(v.data(),&raw.sig,8);std::memcpy(v.data()+8,&raw.exp,2);wr(UC_X86_REG_FP0+i,v);
  }}
  wr(UC_X86_REG_FPTAG,tags);wr(UC_X86_REG_MXCSR,c.mxcsr);
  for(unsigned i=0;i<8;++i){alignas(16) auto v=c.xmm[i];wr(UC_X86_REG_XMM0+i,v);}
 }
 void save(X86Context& c){
  rd(UC_X86_REG_EAX,c.eax);rd(UC_X86_REG_EBX,c.ebx);rd(UC_X86_REG_ECX,c.ecx);rd(UC_X86_REG_EDX,c.edx);
  rd(UC_X86_REG_ESI,c.esi);rd(UC_X86_REG_EDI,c.edi);rd(UC_X86_REG_EBP,c.ebp);rd(UC_X86_REG_ESP,c.esp);rd(UC_X86_REG_EIP,c.eip_atual);
  u32 flags=0;rd(UC_X86_REG_EFLAGS,flags);cars_set_status_flags(c,flags);c.of=(flags>>11)&1;c.df=(flags>>10)&1;c.eflags_extra=flags&~0xcd5u;
  rd(UC_X86_REG_FPCW,c.x87_control);std::uint16_t sw=0,tags=0;rd(UC_X86_REG_FPSW,sw);rd(UC_X86_REG_FPTAG,tags);
  c.x87_top=(sw>>11)&7;c.x87_status=sw&~0x3800u;c.x87_used=0;
  for(unsigned i=0;i<8;++i){if(((tags>>(2*i))&3)==3)continue;c.x87_used|=1u<<i;
   alignas(8) std::array<std::uint8_t,10> v{};rd(UC_X86_REG_FP0+i,v);
   std::uint64_t sig;std::uint16_t exp;std::memcpy(&sig,v.data(),8);std::memcpy(&exp,v.data()+8,2);c.x87[i]=cars_x87_from_raw(sig,exp);
  }
  rd(UC_X86_REG_MXCSR,c.mxcsr);
  for(unsigned i=0;i<8;++i){alignas(16) std::array<u32,4> v{};rd(UC_X86_REG_XMM0+i,v);c.xmm[i]=v;}
 }
public:
 UnicornCpu(Runtime& runtime,const GuestSpace& memory,u32 teb,u32 sentinel):rt(runtime),gs(memory),end(sentinel){
  check(uc_open(UC_ARCH_X86,UC_MODE_32,&uc),"open");
  try{
   // Guest physical memory is shared with HLE. No host address is a guest address.
   auto ranges=gs.ranges;std::sort(ranges.begin(),ranges.end());
   std::vector<std::pair<std::uint64_t,std::uint64_t>> merged;
   for(auto [lo,hi]:ranges){if(!merged.empty()&&lo<=merged.back().second)merged.back().second=std::max(hi,merged.back().second);else merged.emplace_back(lo,hi);}
   for(auto [lo,hi]:merged){if(lo<gdt+4096&&hi>gdt)throw std::runtime_error("GDT overlaps PE memory");if(lo<api_first+api_size&&hi>api_first)throw std::runtime_error("HLE addresses overlap PE memory");
    check(uc_mem_map_ptr(uc,lo,hi-lo,UC_PROT_READ|UC_PROT_WRITE,gs.base+lo),"shared map");}
   for(const auto& section:rt.code_regions){
    auto lo=section.first&~4095u;auto hi=(std::uint64_t(section.end)+4095)&~std::uint64_t(4095);
    check(uc_mem_protect(uc,lo,hi-lo,UC_PROT_ALL),"executable PE pages");}
   // HLE thunk region has no guest code: stop before executing it.
   check(uc_mem_map(uc,api_first,api_size,UC_PROT_READ|UC_PROT_EXEC),"HLE map");
   check(uc_hook_add(uc,&hook,UC_HOOK_CODE,reinterpret_cast<void*>(&on_api),this,api_first,api_first+api_size-1),"HLE hook");
   check(uc_hook_add(uc,&fault_hook,UC_HOOK_MEM_INVALID,reinterpret_cast<void*>(&on_fault),this,1,0),"fault hook");
   segments(teb);
   // HLE handlers execute outside uc_emu_start, allowing nested stdcall
   // callbacks using the same memory and a separate guest stack frame.
   rt.guest_callback=[this](X86Context& outer,u32 entry,std::span<const u32> args)->u32{
    bool executable=false;
    for(const auto& section:rt.code_regions)if(entry>=section.first&&entry<section.end){executable=true;break;}
    const auto bytes=4*(args.size()+1);
    if(!executable||outer.esp<bytes||!gs.mapped(outer.esp-static_cast<u32>(bytes),bytes))
      throw std::runtime_error("Invalid guest callback address or stack");
    auto nested=outer;nested.esp-=static_cast<u32>(bytes);
    cars_store32(gs.base,nested.esp,end);
    for(unsigned i=0;i<args.size();++i)cars_store32(gs.base,nested.esp+4+4*i,args[i]);
    run(nested,entry);
    if(nested.esp!=outer.esp)throw std::runtime_error("Guest callback stdcall stack imbalance");
    return nested.eax;
   };
  }catch(...){uc_close(uc);uc=nullptr;throw;}
 }
 ~UnicornCpu(){rt.guest_callback={};if(uc)uc_close(uc);}
 void run(X86Context& c,u32 entry){
  c.eip_atual=entry;load(c);unsigned calls=0;
  while(c.eip_atual!=end){
   stop=0;bad_access=false;
   const auto result=uc_emu_start(uc,c.eip_atual,end,0,quantum);save(c);
   if(c.eip_atual==end)break;
   if(result!=UC_ERR_OK){
    if(bad_access)std::fprintf(stderr,"[MEM-FAULT] EIP=0x%08x addr=0x%llx size=%d type=%d\n",c.eip_atual,static_cast<unsigned long long>(bad_addr),bad_size,int(bad_type));
    if(gs.mapped(c.esp,32)){std::fprintf(stderr,"[STACK]");for(unsigned i=0;i<8;++i)std::fprintf(stderr," %08x",cars_load32(gs.base,c.esp+4*i));std::fprintf(stderr,"\n");}
    throw std::runtime_error(std::string("Unicorn guest fault EIP=")+std::to_string(c.eip_atual)+": "+uc_strerror(result));
   }
   if(!stop)continue;
   if(stop>=rt.thunk||((stop-api_first)&15))throw std::runtime_error("Unicorn HLE address not registered");
   auto h=cars_lookup(c,stop);if(!h)throw std::runtime_error("Unicorn HLE handler missing");
   c.indirect_target=stop;if(c.observe_icall)c.observe_icall(c,stop);
   h(c,gs.base);
   // HLE may write shared memory; invalidate translations before returning.
   check(uc_ctl_remove_cache(uc,rt.image_base,std::uint64_t(rt.image_base)+rt.image_size),"cache invalidate");
   if(++calls%1000==0)std::fprintf(stderr,"[UNICORN] HLE calls=%u EIP=0x%08x\n",calls,c.eip_atual);
   load(c);
  }
 }
};
}
