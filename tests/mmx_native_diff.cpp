#include "direct_context.hpp"
#include <fstream>
#include <iostream>
#include <random>
#include <string_view>
using namespace cars::hle;
#define MMX_CASES \
 CASE(punpcklbw,0x60) \
 CASE(punpcklwd,0x61) \
 CASE(punpckldq,0x62) \
 CASE(punpckhbw,0x68) \
 CASE(punpckhwd,0x69) \
 CASE(punpckhdq,0x6a) \
 CASE(pand,0xdb) \
 CASE(pandn,0xdf) \
 CASE(por,0xeb) \
 CASE(pxor,0xef) \
 CASE(paddb,0xfc) \
 CASE(paddw,0xfd) \
 CASE(paddd,0xfe) \
 CASE(psubb,0xf8) \
 CASE(psubw,0xf9) \
 CASE(psubd,0xfa) \
 CASE(pcmpeqb,0x74) \
 CASE(pcmpeqw,0x75) \
 CASE(pcmpeqd,0x76) \
 CASE(pcmpgtb,0x64) \
 CASE(pcmpgtw,0x65) \
 CASE(pcmpgtd,0x66) \
 CASE(pmullw,0xd5) \
 CASE(pmulhw,0xe5) \
 CASE(pmaddwd,0xf5) \
 CASE(paddsb,0xec) \
 CASE(paddsw,0xed) \
 CASE(psubsb,0xe8) \
 CASE(psubsw,0xe9) \
 CASE(paddusb,0xdc) \
 CASE(paddusw,0xdd) \
 CASE(psubusb,0xd8) \
 CASE(psubusw,0xd9) \
 CASE(packsswb,0x63) \
 CASE(packssdw,0x6b) \
 CASE(packuswb,0x67) \
 CASE(psllw,0xf1) \
 CASE(pslld,0xf2) \
 CASE(psllq,0xf3) \
 CASE(psrlw,0xd1) \
 CASE(psrld,0xd2) \
 CASE(psrlq,0xd3) \
 CASE(psraw,0xe1) \
 CASE(psrad,0xe2)
struct Case {const char* name;unsigned op;CarsMmx kind;};
#define CASE(m,b) {#m,b,CarsMmx::m},
static constexpr Case cases[]={MMX_CASES};
#undef CASE
#if defined(__x86_64__)
static std::uint64_t native(unsigned op,std::uint64_t a,std::uint64_t b){
 std::uint64_t r=0;
 switch(op){
#define CASE(m,byte) case byte: asm volatile("movq %1, %%mm0; movq %2, %%mm1; " #m " %%mm1, %%mm0; movq %%mm0,%0; emms":"=m"(r):"m"(a),"m"(b):"mm0","mm1","memory");break;
 MMX_CASES
#undef CASE
 default:throw std::runtime_error("no native oracle");
 }return r;
}
#endif
int main(int argc,char** argv){try{
 if(argc!=3)throw std::runtime_error("usage: --capture or --replay file");
 bool capture=std::string_view(argv[1])=="--capture";
 std::ofstream out;std::ifstream in;
 if(capture)out.open(argv[2]);else in.open(argv[2]);
 if(capture?!out:!in)throw std::runtime_error("vectors open");
 std::vector<std::uint8_t> memory(0x4000);
 Runtime rt;rt.base=memory.data();rt.mapped=[&](u32 a,std::size_t n){return std::uint64_t(a)+n<=memory.size();};
 DirectContext direct(rt);DirectContext::Session session(direct);
 std::mt19937_64 rng(0x4d4d58);unsigned n=0;
 for(const auto& k:cases)for(unsigned i=0;i<128;++i){
  const std::uint64_t a=rng(),b=i<8?i==0?0:i==1?15:i==2?16:i==3?31:i==4?32:i==5?63:i==6?64:~0ull:rng();
  std::uint64_t expected=0;
  if(capture){
#if defined(__x86_64__)
   expected=native(k.op,a,b);out<<k.name<<' '<<a<<' '<<b<<' '<<expected<<'\n';
#else
   throw std::runtime_error("capture requires native x86-64");
#endif
  }else{std::string name;std::uint64_t aa,bb;if(!(in>>name>>aa>>bb>>expected)||name!=k.name||aa!=a||bb!=b)throw std::runtime_error("vector identity mismatch");}
  // Actual decoded register instruction, synthetic bytes only.
  std::array<std::uint8_t,3> pe={0x0f,std::uint8_t(k.op),0xc1};
  std::copy(pe.begin(),pe.end(),memory.begin()+0x1000);
  rt.code_regions={{".text",0x1000,0x1003,pe}};
  X86Context c;c.x87[0]=cars_x87_from_raw(a,0xffff);c.x87[1]=cars_x87_from_raw(b,0xffff);c.x87_top=5;c.x87_used=3;c.cf=1;c.zf=1;
  direct.step(c,0x1000);
  if(cars_mmx_read(c,0)!=expected||cars_mmx_compute(a,b,k.kind)!=expected||c.x87_top||c.x87_used!=0xff||!c.cf||!c.zf||c.eip_atual!=0x1003||cars_x87_raw(c.x87[0]).exp!=0xffff)
    throw std::runtime_error(std::string("MMX mismatch ")+k.name+" vector "+std::to_string(i));
  ++n;
 }
 // Verify MOVD zero extends, MOVQ stores 64 bits, and EMMS empties x87 tags.
 auto step=[&](X86Context& c,std::initializer_list<std::uint8_t> bytes){std::vector<std::uint8_t> pe(bytes);std::copy(pe.begin(),pe.end(),memory.begin()+0x1000);rt.code_regions={{".text",0x1000,0x1000+u32(pe.size()),pe}};direct.step(c,0x1000);};
 X86Context c;c.eax=0xdeadbeef;c.x87_top=4;
 step(c,{0x0f,0x6e,0xc0});if(cars_mmx_read(c,0)!=0xdeadbeef||c.x87_top||c.x87_used!=0xff)throw std::runtime_error("movd");
 c.ebx=0x2000;step(c,{0x0f,0x7f,0x03});if(cars_mmx_load(memory.data(),0x2000,8)!=0xdeadbeef)throw std::runtime_error("movq store");
 step(c,{0x0f,0x77});if(c.x87_used)throw std::runtime_error("emms");
 if(!capture){std::string extra;if(in>>extra)throw std::runtime_error("extra vectors");}
 std::cout<<"MMX native differential vectors passed: "<<n<<'\n';return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
