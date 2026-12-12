#pragma once
#include <cstdint>

namespace cars::hle {
// Short, non-accumulating windows. Charge only CPU actually spent on this
// host thread. Existing waits, preemption and late frames earn idle credit.
struct CpuShare {
 std::int64_t start=-1,baseline=0;
 unsigned pause_ms(std::int64_t wall,std::int64_t cpu){
  if(cpu<0||start<0||wall<start||cpu<baseline||wall-start>=20000){
   start=cpu<0?-1:wall;
   baseline=cpu;
   return 0;
  }
  if(cpu-baseline<16000)return 0;
  const auto remaining=20000-(wall-start);
  return static_cast<unsigned>(remaining/1000);
 }
};
}
