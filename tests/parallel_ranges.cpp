#include "../runtime/guest/parallel_ranges.hpp"
#include <cstdio>

struct Synthetic {
 std::array<std::atomic<unsigned>,512> visits{};
 static void apply(void* arg,unsigned begin,unsigned end) noexcept {
  auto& self=*static_cast<Synthetic*>(arg);
  for(unsigned i=begin;i<end;++i)++self.visits[i];
 }
};
int main(){
 cars::hle::ParallelRanges pool;
 Synthetic data;
 unsigned total=0;
 for(unsigned round=0;round<100;++round){
  for(unsigned budget:{1u,4u,8u,2u,1u,8u}){
   for(unsigned n:{0u,1u,23u,47u,48u,191u,192u,257u,512u}){
    unsigned ready=pool.start(&data,Synthetic::apply,n,budget);
    if(ready>n)return 3;
    for(unsigned i=0;i<ready;++i)if(data.visits[i]!=1)return 4;
    pool.join();
    total+=n;
    for(unsigned i=0;i<data.visits.size();++i)
     if(data.visits[i].exchange(0)!=unsigned(i<n))return 1;
   }
  }
 }
 if(pool.serial_items+pool.parallel_items!=total||pool.max_lanes>8)return 2;
 std::printf("items=%u lanes=%u parallel=%llu\n",total,pool.max_lanes,
             static_cast<unsigned long long>(pool.parallel_items));
}
