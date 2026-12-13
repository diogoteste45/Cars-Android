#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <system_error>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#ifdef __ANDROID__
#include <sched.h>
#endif

namespace cars::hle {
// A single submitting thread also processes its own slice. Workers never
// access guest memory. The submitter waits before reusing the host buffers.
class ParallelRanges {
 using Fn=void(*)(void*,unsigned,unsigned) noexcept;
 std::mutex mutex;
 std::condition_variable work,finished;
 std::array<std::thread,7> workers;
 unsigned created=0,remaining=0,lanes=1,size=0;
 std::uint64_t generation=0;
 bool closing=false,pending=false;
 void* data=nullptr;
 Fn fn=nullptr;
 void slice(unsigned id) noexcept {
  const auto low=size*id/lanes,high=size*(id+1)/lanes;
#ifdef __ANDROID__
  const auto core=sched_getcpu();
  if(core>=0&&core<32)cores.fetch_or(1u<<core,std::memory_order_relaxed);
#endif
  fn(data,low,high);
 }
 void worker(unsigned id){
  std::uint64_t seen=0;
  std::unique_lock lock(mutex);
  for(;;){
   work.wait(lock,[&]{return closing||generation!=seen;});
   if(closing)return;
   seen=generation;
   if(id>=lanes)continue;
   lock.unlock();
   slice(id);
   lock.lock();
   if(!--remaining)finished.notify_one();
  }
 }
public:
 std::atomic<std::uint32_t> cores{0};
 unsigned max_lanes=1;
 std::uint64_t parallel_items=0,serial_items=0,batch_us=0;
 ~ParallelRanges(){
  join();
  {std::lock_guard lock(mutex);closing=true;}
  work.notify_all();
  for(auto& t:workers)if(t.joinable())t.join();
 }
 // Only the submitting thread calls these functions. The returned
 // prefix is ready for immediate consumption. join() publishes the rest.
 void join(){
  if(!pending)return;
  const auto begin=std::chrono::steady_clock::now();
  std::unique_lock lock(mutex);
  finished.wait(lock,[this]{return remaining==0;});
  pending=false;
  batch_us+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-begin).count();
 }
 void run(void* arg,Fn callback,unsigned n,unsigned budget){
  start(arg,callback,n,budget);
  join();
 }
 unsigned start(void* arg,Fn callback,unsigned n,unsigned budget){
  join();
  const auto begin=std::chrono::steady_clock::now();
  const unsigned wanted=std::min({8u,budget,n/24});
  if(wanted<2){
   serial_items+=n;callback(arg,0,n);
   batch_us+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-begin).count();
   return n;
  }
  std::unique_lock lock(mutex);
  while(created+1<wanted){
   try{workers[created]=std::thread(&ParallelRanges::worker,this,created+1);}
   catch(const std::system_error&){break;}
   ++created;
  }
  lanes=std::min(wanted,created+1);
  max_lanes=std::max(max_lanes,lanes);
  if(lanes==1)serial_items+=n;else parallel_items+=n;
  remaining=lanes-1;size=n;data=arg;fn=callback;++generation;
  lock.unlock();work.notify_all();
  slice(0);
  pending=lanes>1;
  batch_us+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-begin).count();
  return n/lanes;
 }
};
}
