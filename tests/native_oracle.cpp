// Only synthetic fixtures are executed here, never bytes from Cars.exe.
// Native x86-64 oracle. SIGFPE is caught ONLY in this reference program.
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <bit>
#include <csignal>
#include <csetjmp>
#include <stdexcept>
#include <string>
struct alignas(16) Fx {std::uint8_t v[512]{};};
template<class T> T get(const Fx& f,unsigned off){T v;std::memcpy(&v,f.v+off,sizeof(v));return v;}
template<class T> void put(Fx& f,unsigned off,T v){std::memcpy(f.v+off,&v,sizeof(v));}
static sigjmp_buf de_return;
static volatile sig_atomic_t in_instruction=0;
static void de_signal(int, siginfo_t* info,void*){
 if(in_instruction&&(info->si_code==FPE_INTDIV||info->si_code==FPE_INTOVF))siglongjmp(de_return,1);
 std::_Exit(125);
}
struct Request {
 std::uint32_t a{},c{},d{},flags{};
 alignas(256) std::uint8_t arena[256]{};
 Fx in,out,saved;
 std::uint64_t outflags{};
};
__attribute__((noinline)) static void execute(unsigned id,Request& q){
 auto a=q.a,c=q.c,d=q.d;auto ptr=q.arena+128;
 const std::uint64_t flags=(q.flags&0x8d5u)|0x202u;
 std::uint64_t outflags{};
#define NATIVE(ID, BYTES) case ID: asm volatile( \
 "fxrstor64 %[input]\n\tpushq %[flags]\n\tpopfq\n\t" BYTES "\n\tpushfq\n\tpopq %[of]\n\tfxsave64 %[output]\n\tfxrstor64 %[saved]" \
 : "+&a"(a),"+&c"(c),"+&d"(d),"+&b"(ptr),[of]"=&r"(outflags),[output]"=m"(q.out) \
 : [input]"m"(q.in),[saved]"m"(q.saved),[flags]"r"(flags) \
 : "cc","memory","st","st(1)","st(2)","st(3)","st(4)","st(5)","st(6)","st(7)", \
 "xmm0","xmm1","xmm2","xmm3","xmm4","xmm5","xmm6","xmm7","xmm8","xmm9","xmm10","xmm11","xmm12","xmm13","xmm14","xmm15");break;
 switch(id){
#include "native_cases_generated.inc"
 default:throw std::runtime_error("bad case");
 }
#undef NATIVE
 q.a=a;q.c=c;q.d=d;q.outflags=outflags&0x8d5u;
}
static void snapshot(Fx& f){asm volatile("fxsave64 %0":"=m"(f)::"memory");}
static void restore(const Fx& f){asm volatile("fxrstor64 %0"::"m"(f):"memory","st","st(1)","st(2)","st(3)","st(4)","st(5)","st(6)","st(7)","xmm0","xmm1","xmm2","xmm3","xmm4","xmm5","xmm6","xmm7","xmm8","xmm9","xmm10","xmm11","xmm12","xmm13","xmm14","xmm15");}
int main(int argc,char** argv){
 if(argc!=2)return 2;
 const std::string family=argv[1];
 struct sigaction sa{};sa.sa_sigaction=de_signal;sa.sa_flags=SA_SIGINFO;sigemptyset(&sa.sa_mask);sigaction(SIGFPE,&sa,nullptr);
 unsigned form,flags;
 while(std::cin>>form>>flags){
  Request q{};q.flags=flags;snapshot(q.saved);q.in=q.saved;
  // Set a known guest FP environment. Preserve the hardware MXCSR mask.
  put<std::uint16_t>(q.in,0,0x037f);put<std::uint16_t>(q.in,2,0);q.in.v[4]=0;
  put<std::uint32_t>(q.in,24,0x1f80);
  std::memset(q.in.v+32,0,128+256);
  std::uint64_t data=0;std::uint32_t mx=0;unsigned offset=0;
  if(family=="alu"){
   std::uint32_t d;std::cin>>q.a>>q.c>>q.d>>d;data=d;std::memcpy(q.arena+128,&d,4);
  }else if(family=="sse"){
   offset=1000;std::cin>>mx>>q.a;put(q.in,24,mx);
   for(unsigned i=0;i<32;++i){std::uint32_t v;std::cin>>v;put(q.in,160+i*4,v);}
   for(unsigned i=0;i<4;++i){std::uint32_t v;std::cin>>v;std::memcpy(q.arena+128+i*4,&v,4);}
  }else if(family=="x87"){
   offset=2000;unsigned cw,top,xe,ye;std::uint64_t xs,ys;
   std::cin>>q.a>>cw>>top>>xs>>xe>>ys>>ye>>data;
   put<std::uint16_t>(q.in,0,cw);put<std::uint16_t>(q.in,2,top<<11);
   q.in.v[4]=std::uint8_t((1u<<top)|(1u<<((top+1)&7)));
   put(q.in,32,xs);put<std::uint16_t>(q.in,40,xe);
   put(q.in,48,ys);put<std::uint16_t>(q.in,56,ye);
   std::memcpy(q.arena+128,&data,8);
  }else return 2;
  if(!std::cin)return 3;
  // The state lives in the caller. The faulting asm is a separate stack frame.
  const auto original_a=q.a,original_c=q.c,original_d=q.d;
  bool fault=false;
  if(sigsetjmp(de_return,1)==0){in_instruction=1;execute(offset+form,q);in_instruction=0;}
  else{in_instruction=0;fault=true;restore(q.saved);q.a=original_a;q.c=original_c;q.d=original_d;q.outflags=flags;q.out=q.in;}
  if(family=="alu"){
   std::uint32_t result;std::memcpy(&result,q.arena+128,4);
   std::cout<<unsigned(fault)<<' '<<q.a<<' '<<q.c<<' '<<q.d<<' '<<q.outflags<<' '<<result<<'\n';
  }else if(family=="sse"){
   if(fault)return 4;
   std::cout<<q.a<<' '<<q.outflags<<' '<<get<std::uint32_t>(q.out,24);
   for(unsigned i=0;i<32;++i)std::cout<<' '<<get<std::uint32_t>(q.out,160+i*4);
   for(unsigned i=0;i<4;++i){std::uint32_t v;std::memcpy(&v,q.arena+128+4*i,4);std::cout<<' '<<v;}
   std::cout<<'\n';
  }else{
   if(fault)return 5;
   const auto sw=get<std::uint16_t>(q.out,2);const unsigned top=(sw>>11)&7,tag=q.out.v[4];
   std::uint64_t result;std::memcpy(&result,q.arena+128,8);
   std::cout<<q.a<<' '<<q.outflags<<' '<<sw<<' '<<get<std::uint16_t>(q.out,0)<<' '<<tag<<' '<<result;
   for(unsigned i=0;i<8;++i)if(tag&(1u<<((top+i)&7)))std::cout<<' '<<get<std::uint64_t>(q.out,32+i*16)<<' '<<get<std::uint16_t>(q.out,40+i*16);
   std::cout<<'\n';
  }
 }
}
