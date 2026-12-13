#pragma once
#include <cstdint>

namespace cars::hle {
// At LIGHT keep the optional CPU budget. At MODERATE the Android
// backend applies a separate cooldown. With no thermal warning, avoid
// adding idle time once a frame is late or while waiting for first output.
inline bool ease_for_frame(bool enabled,int thermal,bool started,
                           std::int64_t elapsed_us,unsigned fps){
 if(!enabled||thermal>=2)return false;
 if(thermal!=0)return true;
 return started&&fps&&elapsed_us>=0&&elapsed_us<1000000/fps;
}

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
