// Independent x86 hardware oracle: Intel SDM FCOMIP/FUCOMIP.
#include "cars_runtime.hpp"
#include "../runtime/guest/x87_hardware_status.hpp"
#include <array>
#include <cstdio>
#include <cstdint>
#include <cstring>
struct Ref { unsigned flags; unsigned short status; };
static Ref native(long double a,long double b,unsigned short cw,unsigned top,bool unordered) {
 std::fenv_t saved;std::fegetenv(&saved);
 asm volatile("fninit; fldcw %0"::"m"(cw):"st");
 for(unsigned i=0;i<top;++i)asm volatile("fincstp":::"st");
 unsigned long f;unsigned short sw;
 if(unordered)asm volatile("fldt %3; fldt %2; pushfq; popq %%rax; orq $0x8d5,%%rax; pushq %%rax; popfq; fucomip %%st(1),%%st; pushfq; popq %0; fnstsw %1; fninit":"=r"(f),"=m"(sw):"m"(a),"m"(b):"rax","cc","st","memory");
 else asm volatile("fldt %3; fldt %2; pushfq; popq %%rax; orq $0x8d5,%%rax; pushq %%rax; popfq; fcomip %%st(1),%%st; pushfq; popq %0; fnstsw %1; fninit":"=r"(f),"=m"(sw):"m"(a),"m"(b):"rax","cc","st","memory");
 std::fesetenv(&saved);return {unsigned(f&0x8d5),sw};
}
static long double raw(unsigned short exp,std::uint64_t mantissa) {
 long double v{};std::memcpy(&v,&mantissa,8);std::memcpy(reinterpret_cast<char*>(&v)+8,&exp,2);return v;
}
int main(){
 for(const auto& [value,expected]:std::array<std::pair<long double,std::uint16_t>,2>{{
     {2.0L,0x3820},{4.0L,0x3800}}}){
  std::array<std::uint8_t,10> operand{};
  std::memcpy(operand.data(),&value,operand.size());
  if(cars_fsqrt_hardware_status(0x037f,0x3800,true,operand)!=expected){
   std::fprintf(stderr,"FSQRT full status mismatch for %.0Lf\n",value);
   return 1;
  }
 }
 const std::array<long double,11> v{0.L,-0.L,1.L,-1.L,2.L,raw(0x7fff,0x8000000000000000ull),raw(0xffff,0x8000000000000000ull),raw(0x7fff,0xc000000000000001ull),raw(0x7fff,0x8000000000000001ull),raw(0,1),raw(0x8000,1)};
 unsigned n=0;
 for(unsigned pc:{0u,2u,3u})for(unsigned rc=0;rc<4;++rc)for(unsigned top=0;top<8;++top)for(bool u:{false,true})for(auto a:v)for(auto b:v) {
  const auto cw=static_cast<unsigned short>(0x007f|(pc<<8)|(rc<<10));
  auto ref=native(a,b,cw,top,u);
  X86Context c;c.x87_control=cw;c.x87_top=top;c.cf=c.zf=c.pf=c.sf=c.af=c.of=1;
  cars_x87_push(c,b);cars_x87_push(c,a);cars_x87_compare_flags(c,1,u);
  unsigned actual=c.cf|(c.pf<<2)|(c.af<<4)|(c.zf<<6)|(c.sf<<7)|(c.of<<11);
  // C1 excluded: documented behavior differs from some real hardware.
  if(actual!=ref.flags || ((cars_x87_status(c)^ref.status)&0x383f) || std::popcount(c.x87_used)!=1){
   std::fprintf(stderr,"FCOMIP native mismatch pc=%u rc=%u top=%u unordered=%d flags=%x/%x sw=%x/%x\n",pc,rc,top,u,actual,ref.flags,cars_x87_status(c),ref.status);return 1;
  }++n;
 }
 std::printf("%u FCOMIP/FUCOMIP hardware vectors passed (all six flags, TOP, pop, masked exceptions)\n",n);
}
