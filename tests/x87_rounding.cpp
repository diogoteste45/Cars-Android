#include "cars_runtime.hpp"
#include <iostream>

int main() {
 unsigned checked=0;
 for(unsigned mode=0;mode<4;++mode) for(unsigned bytes : {4u,8u})
 for(int sign : {-1,1}) {
  const long double value=sign*(1.0L+std::ldexp(1.0L,bytes==4?-24:-53));
  const std::uint16_t control=std::uint16_t(0x037f|(mode<<10));
  std::array<std::uint8_t,16> expected{},actual{};
  std::uint16_t status=0;
  std::fenv_t saved;
  std::feholdexcept(&saved);
  if(bytes==4) {
   __asm__ volatile("fldcw %2; fldt %3; fstps %0; fnstsw %1"
       : "=m"(expected), "=am"(status) : "m"(control), "m"(value) : "st");
  } else {
   __asm__ volatile("fldcw %2; fldt %3; fstpl %0; fnstsw %1"
       : "=m"(expected), "=am"(status) : "m"(control), "m"(value) : "st");
  }
  std::fesetenv(&saved);
  X86Context c;
  c.x87_control=control;
  cars_x87_push(c,value);
  cars_x87_store(c,actual.data(),0,bytes);
  if(actual!=expected || ((c.x87_status^status)&0x023f)) {
   std::cerr<<"FST rounding mismatch: mode="<<mode<<" bytes="<<bytes
       <<" sign="<<sign<<" actual status="<<c.x87_status
       <<" expected status="<<(status&0x023f)<<'\n';
   return 1;
  }
  ++checked;
 }
 std::cout<<checked<<" x87 stores checked against native x86 rounding\n";
}
