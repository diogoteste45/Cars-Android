#include "direct_context.hpp"
#include <sstream>
#include <iostream>
using namespace cars::hle;
int main(){try{
 std::vector<std::uint8_t> mem(0x4000);
 // mov eax,5; add eax,7; push eax; pop ebx; cmp ebx,12; jnz bad; ret
 const std::vector<std::uint8_t> pe={0xb8,5,0,0,0,0x83,0xc0,7,0x50,0x5b,0x83,0xfb,12,0x75,1,0xc3,0xcc};
 constexpr u32 entry=0x1000,end=0x3456;
 std::copy(pe.begin(),pe.end(),mem.begin()+entry);
 Runtime rt;rt.base=mem.data();
 rt.mapped=[&](u32 p,std::size_t n){return std::uint64_t(p)+n<=mem.size();};
 rt.code_regions.push_back({".text",entry,entry+static_cast<u32>(pe.size()),pe});
 X86Dispatch table;table.direct_fallback=&DirectContext::dispatch;
 X86Context c;c.dispatch=&table;c.eip_atual=entry;c.esp=0x3000;
 cars_store32(rt.base,c.esp,end);
 DirectContext direct(rt);DirectContext::Session session(direct);std::ostringstream log;direct.log=&log;
 for(unsigned i=0;i<16&&c.eip_atual!=end;++i)x86_icall(c,rt.base,c.eip_atual);
 if(c.eip_atual!=end||c.eax!=12||c.ebx!=12||!c.zf||direct.instructions!=7||direct.unique_addresses()!=7)
  throw std::runtime_error("direct dispatch result");
 if(log.str().find(".text")==std::string::npos)throw std::runtime_error("missing TSV row");
 auto rejected=[&](u32 target){try{direct.step(c,target);}catch(const std::runtime_error&){return true;}return false;};
 mem[entry+1]^=1;auto saved=c.eax;
 if(!rejected(entry)||c.eax!=saved)throw std::runtime_error("modified code executed");
 mem[entry+1]^=1;
 if(!rejected(0x2000)||!rejected(entry+16))throw std::runtime_error("invalid/unsupported target accepted");
 // A valid, unsupported instruction becomes a guest illegal-instruction fault.
 const std::vector<std::uint8_t> unsupported={0x0f,0xa2}; // CPUID (AOT supports it, fallback does not)
 std::copy(unsupported.begin(),unsupported.end(),mem.begin()+entry);
 rt.code_regions[0]={".text",entry,entry+2,unsupported};
 bool guest_fault=false;try{direct.step(c,entry);}catch(const CarsGuestFault& e){guest_fault=e.code==0xc000001du&&e.address==entry;}
 if(!guest_fault)throw std::runtime_error("unsupported opcode must produce guest fault");
 rt.code_regions[0].name="fixed";
 if(!rejected(entry))throw std::runtime_error("non-text region executed");
 std::cout<<"Verified direct-context dispatch, flags, stack, logging, and byte guard passed\n";
 return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
