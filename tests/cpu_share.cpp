#include "../runtime/guest/cpu_share.hpp"
#include <cassert>
using namespace cars::hle;
int main(){
 CpuShare s;
 assert(!s.pause_ms(0,0));
 assert(!s.pause_ms(14000,14000));
 assert(s.pause_ms(16000,16000)==4);
 assert(!s.pause_ms(20000,16000));
 assert(s.pause_ms(38000,32000)==2);
 assert(!s.pause_ms(40000,32000));
 assert(!s.pause_ms(59000,36000));
 assert(!s.pause_ms(60000,-1));
 assert(!s.pause_ms(78000,54000));
 assert(!s.pause_ms(500000,460000));
}
