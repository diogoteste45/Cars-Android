#include "direct_context.hpp"
#include <sstream>
#include <iostream>
using namespace cars::hle;
int main(){try{
 VisitedAddresses visited;
 constexpr u32 edges[]={0,1,63,64,16383,16384,0x7fffff,0x800000,0x80000000,0xffffffff};
 for(auto ip:edges)if(!visited.mark(ip))throw std::runtime_error("coverage alias");
 for(auto ip:edges)if(visited.mark(ip))throw std::runtime_error("duplicate coverage");
 if(visited.size()!=std::size(edges))throw std::runtime_error("coverage count");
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
 c.eax=42;
 direct.step(c,entry);
 if(c.eax!=5||direct.decode_hits!=1||direct.unique_addresses()!=7)
  throw std::runtime_error("fixed decode cache miss or stale register");
 c.eax=100;
 direct.step(c,entry+5);
 if(c.eax!=107||direct.decode_hits!=2)throw std::runtime_error("cached add ignored live register");
 auto replacement=pe;
 replacement[1]=9;
 mem[entry+1]=9;
 rt.code_regions[0].original=replacement;
 direct.step(c,entry);
 if(c.eax!=9||direct.decode_hits!=2)throw std::runtime_error("stale operand after PE replacement");
 rt.code_regions[0].original=pe;
 mem[entry+1]=5;
 direct.step(c,entry);
 if(c.eax!=5)throw std::runtime_error("stale operand after PE restore");
 rt.mapped=[](u32,std::size_t){return false;};
 if(!rejected(entry))throw std::runtime_error("cached instruction ignored unmap");
 rt.mapped=[&](u32 p,std::size_t n){return std::uint64_t(p)+n<=mem.size();};
 mem[entry+1]^=1;auto saved=c.eax;
 if(!rejected(entry)||c.eax!=saved)throw std::runtime_error("modified code executed");
 mem[entry+1]^=1;
 if(!rejected(0x2000)||!rejected(entry+16))throw std::runtime_error("invalid/unsupported target accepted");
 // A valid, unsupported instruction becomes a guest illegal-instruction fault.
 const std::vector<std::uint8_t> unsupported={0x0f,0x0b}; // UD2
 std::copy(unsupported.begin(),unsupported.end(),mem.begin()+entry);
 rt.code_regions[0]={".text",entry,entry+2,unsupported};
 bool guest_fault=false;try{direct.step(c,entry);}catch(const CarsGuestFault& e){guest_fault=e.code==0xc000001du&&e.address==entry;}
 if(!guest_fault)throw std::runtime_error("unsupported opcode must produce guest fault");
 rt.code_regions[0].name="fixed";
 if(!rejected(entry))throw std::runtime_error("non-text region executed");
 rt.code_regions[0]={ "dynamic",entry,entry+6,{},true };
 const std::uint8_t live[]={0xb8,42,0,0,0,0x90};
 std::copy(std::begin(live),std::end(live),mem.begin()+entry);
 direct.step(c,entry);
 if(c.eax!=42||c.eip_atual!=entry+5)throw std::runtime_error("dynamic bytes ignored");
 const auto before_live=direct.decode_hits;
 c.eax=0;
 direct.step(c,entry);
 if(c.eax!=42||direct.decode_hits!=before_live+1)
  throw std::runtime_error("unchanged live instruction was not reused");
 const auto hits=direct.decode_hits;
 mem[entry+1]=77;
 direct.step(c,entry);
 if(c.eax!=77||direct.decode_hits!=hits)throw std::runtime_error("dynamic instruction reused stale bytes");
 rt.mapped=[&](u32 p,std::size_t n){return std::uint64_t(p)+n<=entry+2;};
 if(!rejected(entry)||c.eax!=77)throw std::runtime_error("truncated dynamic instruction executed");
 rt.mapped=[&](u32 p,std::size_t n){return std::uint64_t(p)+n<=mem.size();};
 // lock dec byte ptr [eax]; shl edx,1; pushfd; pop ecx
 const std::vector<std::uint8_t> alu={0xf0,0xfe,0x08,0xd1,0xe2,0x9c,0x59};
 std::copy(alu.begin(),alu.end(),mem.begin()+entry);
 rt.code_regions[0]={".text",entry,entry+static_cast<u32>(alu.size()),alu};
 c.eax=0x2000;c.edx=0x80000000u;c.esp=0x3000;c.cf=1;mem[c.eax]=1;
 direct.step(c,entry);
 if(mem[c.eax]||!c.zf||!c.cf)throw std::runtime_error("lock dec flags or result");
 while(c.eip_atual<entry+alu.size())direct.step(c,c.eip_atual);
 if(c.edx||!c.zf||!c.cf||!c.of||c.esp!=0x3000||c.ecx!=cars_flags(c))
  throw std::runtime_error("shift or stack flags");
 // REP MOVSB advances a single iteration per dispatcher entry.
 const std::vector<std::uint8_t> copy={0xf3,0xa4};
 std::copy(copy.begin(),copy.end(),mem.begin()+entry);
 rt.code_regions[0]={".text",entry,entry+2,copy};
 c.esi=0x2000;c.edi=0x2010;c.ecx=2;c.df=0;
 mem[0x2000]=17;mem[0x2001]=23;
 direct.step(c,entry);
 if(c.eip_atual!=entry||c.ecx!=1||mem[0x2010]!=17)throw std::runtime_error("REP restart");
 direct.step(c,entry);
 if(c.eip_atual!=entry+2||c.ecx||mem[0x2011]!=23)throw std::runtime_error("REP completion");
 rt.code_regions.push_back({"dynamic",0x2010,0x2020,{},true});
 c.esi=0x2000;c.edi=0x2010;c.ecx=1;mem[0x2000]=90;
 direct.step(c,entry);
 if(mem[0x2010]!=90)throw std::runtime_error("guest write into dynamic region blocked");
 c.esi=0x2000;c.edi=entry;c.ecx=1;
 if(!rejected(entry)||mem[entry]!=copy[0])throw std::runtime_error("guest write into read-only code");
 // CMOVG EAX,EBX; SETLE CL; BSWAP EAX.
 const std::vector<std::uint8_t> conditional={0x0f,0x4f,0xc3,0x0f,0x9e,0xc1,0x0f,0xc8};
 std::copy(conditional.begin(),conditional.end(),mem.begin()+entry);
 rt.code_regions[0]={".text",entry,entry+static_cast<u32>(conditional.size()),conditional};
 c.eax=1;c.ebx=0x12345678;c.zf=1;c.sf=c.of=0;
 direct.step(c,entry);
 if(c.eax!=1)throw std::runtime_error("untaken CMOV changed register");
 direct.step(c,c.eip_atual);
 if((c.ecx&255u)!=1)throw std::runtime_error("SETcc condition");
 c.zf=0;
 direct.step(c,entry);
 direct.step(c,entry+6);
 if(c.eax!=0x78563412)throw std::runtime_error("taken CMOV or BSWAP");
 // XORPS XMM0,XMM0; FLD dword [EAX]; FSQRT; FNSTSW AX.
 const std::vector<std::uint8_t> fp={0x0f,0x57,0xc0,0xd9,0x00,0xd9,0xfa,0xdf,0xe0,0xdd,0xc0};
 std::copy(fp.begin(),fp.end(),mem.begin()+entry);
 rt.code_regions[0]={".text",entry,entry+static_cast<u32>(fp.size()),fp};
 c.xmm[0]={1,2,3,4};c.eax=0x2000;
 cars_store32(rt.base,c.eax,std::bit_cast<u32>(4.0f));
 direct.step(c,entry);
 if(c.xmm[0]!=CarsVec{})throw std::runtime_error("XORPS lanes");
 while(c.eip_atual<entry+fp.size()-2)direct.step(c,c.eip_atual);
 if(cars_x87_to_double(cars_x87_get(c,0))!=2.0||(c.eax&65535u)!=0x3800u)
  throw std::runtime_error("FSQRT result or x87 status word");
 direct.step(c,c.eip_atual);
 if(c.x87_used||c.x87_top!=7)throw std::runtime_error("FFREE changed stack top or retained tag");
 cars_x87_pop(c);
 // FPREM and FPREM1 have different quotient rounding and condition bits.
 const std::vector<std::uint8_t> remainder={0xd9,0xf8,0xd9,0xf5};
 std::copy(remainder.begin(),remainder.end(),mem.begin()+entry);
 rt.code_regions[0]={".text",entry,entry+4,remainder};
 cars_x87_push(c,cars_x87_from_double(4));
 cars_x87_push(c,cars_x87_from_double(7));
 direct.step(c,entry);
 if(cars_x87_to_double(cars_x87_get(c,0))!=3||(cars_x87_status(c)&0x4700u)!=0x200)
  throw std::runtime_error("FPREM result or quotient flags");
 cars_x87_set(c,0,cars_x87_from_double(7));
 direct.step(c,c.eip_atual);
 if(cars_x87_to_double(cars_x87_get(c,0))!=-1||(cars_x87_status(c)&0x4700u)!=0x4000)
  throw std::runtime_error("FPREM1 result or quotient flags");
 // Segment stack slots follow operand width, including a zero GS selector.
 const std::vector<std::uint8_t> segments={0x16,0x17,0x66,0x0f,0xa8,0x66,0x0f,0xa9};
 std::copy(segments.begin(),segments.end(),mem.begin()+entry);
 rt.code_regions[0]={".text",entry,entry+8,segments};
 c.esp=0x3000;
 direct.step(c,entry);
 if(c.esp!=0x2ffc||cars_load32(rt.base,c.esp)!=16)throw std::runtime_error("push ss");
 cars_store32(rt.base,c.esp,24);
 if(!rejected(entry+1)||c.esp!=0x2ffc)throw std::runtime_error("pop ss mismatch");
 cars_store32(rt.base,c.esp,16);
 direct.step(c,entry+1);
 direct.step(c,entry+2);
 if(c.esp!=0x2ffe||cars_load_n(rt.base,c.esp,2)!=0)throw std::runtime_error("push gs");
 direct.step(c,entry+5);
 if(c.esp!=0x3000)throw std::runtime_error("pop gs");
 // FXTRACT is decoded but missing. The collector advances over both sites and deduplicates.
 const std::vector<std::uint8_t> gaps={0xd9,0xf4,0xd9,0xf4,0x90,0x0f,0x0b};
 std::copy(gaps.begin(),gaps.end(),mem.begin()+entry);
 rt.code_regions[0]={".text",entry,entry+static_cast<u32>(gaps.size()),gaps};
 MissingCollector collector;
 const char* log_path="direct-context-missing-test.log";
 if(!collector.open(log_path))throw std::runtime_error("cannot open collector log");
 rt.missing_collector=&collector;
 direct.step(c,entry);
 if(c.eip_atual!=entry+2)throw std::runtime_error("collector did not advance to second site");
 direct.step(c,c.eip_atual);
 if(c.eip_atual!=entry+4)throw std::runtime_error("collector did not deduplicate and advance");
 direct.step(c,c.eip_atual,true);
 if(c.eip_atual!=entry+5)throw std::runtime_error("AOT gap did not use interpreter");
 if(!rejected(c.eip_atual))throw std::runtime_error("collector accepted UD2");
 std::ifstream missing(log_path);
 std::string line;
 if(!std::getline(missing,line)||line.find("fxtract")==std::string::npos||
    line.find("bytes=d9f4 size=2")==std::string::npos||line.find("action=skip")==std::string::npos)
  throw std::runtime_error("invalid collector instruction log");
 if(!std::getline(missing,line)||line.find("action=interpret")==std::string::npos||
    !std::getline(missing,line)||line.find("action=stop")==std::string::npos||
    std::getline(missing,line))
  throw std::runtime_error("collector deduplication or stop log missing");
 std::cout<<"Verified direct-context dispatch, flags, stack, logging, and byte guard passed\n";
 return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
