#include "frame_profile.hpp"
#pragma once
#include "hle.hpp"
#include "cpu_share.hpp"
#include <thread>
#ifdef __ANDROID__
#include <sched.h>
#include <time.h>
#endif
#include <exception>
#include <algorithm>
#include <system_error>

namespace cars::hle {
// Stackful cooperative AOT execution. Every guest thread owns a host C++
// stack, but only one may execute guest code/HLE at a time. This preserves
// generated nested calls across Sleep/Wait/Present without a CPU emulator.
// Guest code checkpoints at block boundaries/backward branches. Blocking waits
// park the host stack until an object is ready or the deadline expires.
class AotScheduler {
 using Clock=std::chrono::steady_clock;
 struct Task {
  X86Context context{};
  std::shared_ptr<Runtime::SyncObject> object;
  u32 stack_allocation=0;
  Clock::time_point wake{}, last_run{};
  std::function<bool()> wait_ready;
  std::thread worker;
 };
 Runtime& rt;
 const u32 end,main_tid;
 std::map<u32,std::shared_ptr<Task>> tasks;
 std::mutex mutex;
 std::condition_variable cv;
 u32 active;
#ifdef __ANDROID__
 // Only the active guest can consume this budget. Blocking HLE calls
 // still park immediately. Keep the 2 ms time slice and bound poll cost.
 unsigned poll_budget=0;
 CpuShare share;
 // Sample at the end of a time slice, never per instruction. Each task
 // keeps a bounded histogram so a spinning renderer cannot hide the loader.
 struct Samples {
  Clock::time_point start=Clock::now();
  std::map<u32,unsigned> ips;
  unsigned total=0,requested_ms=0;
  std::array<unsigned,16> cores{};
  long long previous_cpu=-1;
  void add(u32 tid,u32 ip,unsigned frame,Clock::time_point now){
   ++total;
   const int core=sched_getcpu();
   if(core>=0&&unsigned(core)<cores.size())++cores[core];
   auto cpu_time=[](){
    timespec t{};
    if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t))return -1LL;
    return t.tv_sec*1000000LL+t.tv_nsec/1000;
   };
   if(previous_cpu<0)previous_cpu=cpu_time();
   ++ips[ip];
   if(now-start<std::chrono::seconds(5)&&total<2500)return;
   auto top=std::max_element(ips.begin(),ips.end(),
       [](const auto& a,const auto& b){return a.second<b.second;});
   std::fprintf(stderr,"[SLICE] tid=%u frame=%u samples=%u hot_ip=0x%08X hits=%u\n",
       tid,frame,total,top->first,top->second);
   const auto current=cpu_time();
   const auto wall=std::chrono::duration_cast<std::chrono::milliseconds>(now-start).count();
   char buf[512];int used=0;
   for(unsigned i=0;i<cores.size();++i)if(cores[i])
    used+=std::snprintf(buf+used,sizeof(buf)-used," cpu%u=%u",i,cores[i]);
   cores.fill(0);
   for(unsigned n=0;n<6&&!ips.empty();++n){
    auto high=std::max_element(ips.begin(),ips.end(),[](auto& a,auto& b){return a.second<b.second;});
    used+=std::snprintf(buf+used,sizeof(buf)-used," %08X=%u",high->first,high->second);
    ips.erase(high);
   }
   std::fprintf(stderr,"[CORE] tid=%u wall_ms=%lld thread_us=%lld pause_ms=%u%s\n",
    tid,(long long)wall,current<0||previous_cpu<0?-1LL:current-previous_cpu,requested_ms,buf);
   requested_ms=0;
   previous_cpu=current;
   start=now;ips.clear();total=0;
  }
 };
 std::map<u32,Samples> samples;
#endif
 bool closing=false;
 std::exception_ptr failure;
 struct Cancel {};
 u32 stop_reason() const {return rt.window?static_cast<u32>(rt.window->stop_reason()):0;}
 void check_locked(){
  if(closing)throw Cancel{};
  if(failure)std::rethrow_exception(failure);
  if(auto reason=stop_reason())throw GuestExit{static_cast<int>(reason)};
 }
 void execute(X86Context& c){
  CarsMemoryScope memory_scope(c);
  while(c.eip_atual!=end){
   if(auto reason=stop_reason())throw GuestExit{static_cast<int>(reason)};
   x86_icall(c,rt.base,c.eip_atual);
  }
 }
 // Called only by the active guest thread, with scheduler lock held.
 // If everyone is asleep, that thread acts as the timer until a task is ready.
 void select(std::unique_lock<std::mutex>& lock,u32 from){
  for(;;){
   if(closing)return;
   if(failure||stop_reason()){active=main_tid;cv.notify_all();return;}
   const auto now=Clock::now();
   auto ready=[&](auto& item){auto& t=*item.second;return !t.object->signaled&&!t.object->suspend&&(t.wake<=now||(t.wait_ready&&t.wait_ready()));};
   auto i=tasks.upper_bound(from);
   for(auto j=i;j!=tasks.end();++j)if(ready(*j)){active=j->first;cv.notify_all();return;}
   for(auto j=tasks.begin();j!=i;++j)if(ready(*j)){active=j->first;cv.notify_all();return;}
   auto until=now+std::chrono::milliseconds(10);
   for(const auto& [tid,t]:tasks)if(!t->object->signaled&&!t->object->suspend)until=std::min(until,t->wake);
   cv.wait_until(lock,until);
  }
 }
 void yield(X86Context& c,u32 ms){
  const auto tid=cars_load32(rt.base,c.fs_base+0x24);
  std::unique_lock lock(mutex);check_locked();
  if(active!=tid)throw std::runtime_error("AOT scheduler baton violation");
  auto& t=*tasks.at(tid);
  t.wait_ready={};
  t.wake=ms==0xffffffffu?Clock::time_point::max():Clock::now()+std::chrono::milliseconds(ms);
  select(lock,tid);
  cv.wait(lock,[&]{return closing||active==tid;});
  check_locked();
  t.last_run=Clock::now();
 }
 void park(X86Context& c,Clock::time_point deadline,std::function<bool()> ready){
  const auto tid=cars_load32(rt.base,c.fs_base+0x24);
  std::unique_lock lock(mutex);check_locked();
  if(active!=tid)throw std::runtime_error("AOT scheduler baton violation in wait");
  auto& t=*tasks.at(tid);
  t.wake=deadline;t.wait_ready=std::move(ready);
  struct Clear {Task& t;~Clear(){t.wait_ready={};t.wake={};}} clear{t};
  select(lock,tid);
  cv.wait(lock,[&]{return closing||active==tid;});
  check_locked();
  t.last_run=Clock::now();
 }
 void worker(std::shared_ptr<Task> t){
  const auto tid=t->object->tid;
  {
   std::unique_lock lock(mutex);
   cv.wait(lock,[&]{return closing||active==tid;});
   if(closing)return;
   t->last_run=Clock::now();
  }
  u32 code=0;
  try{
   try{execute(t->context);code=t->context.eax;}
   catch(const GuestThreadExit& e){code=e.code;}
   rt.tls_tebs.erase(t->context.fs_base);
   if(t->stack_allocation&&rt.release_thread_stack)rt.release_thread_stack(t->stack_allocation);
  }
  catch(const Cancel&){return;}
  catch(...){
   std::lock_guard lock(mutex);
   if(!closing){failure=std::current_exception();active=main_tid;cv.notify_all();}
   return;
  }
  std::unique_lock lock(mutex);
  if(closing)return;
  t->object->exit_code=code;t->object->signaled=true;
  select(lock,tid);
 }
 void spawn(X86Context& parent,u32 entry,u32 param,u32 teb,u32 top,u32 block,std::shared_ptr<Runtime::SyncObject> obj){
  auto t=std::make_shared<Task>();
  t->context.checkpoint=parent.checkpoint;t->context.checkpoint_user=parent.checkpoint_user;
  t->context.memory_mapped=parent.memory_mapped;t->context.memory_user=parent.memory_user;
  t->context.dispatch=parent.dispatch;t->context.block_end=end;t->context.fs_base=teb;t->context.esp=top-8;t->context.eip_atual=entry;
  t->context.observe_icall=parent.observe_icall;t->context.observe_edge=parent.observe_edge;t->context.observe_missing=parent.observe_missing;
  t->context.observe_return=parent.observe_return;t->context.observe_slot_change=parent.observe_slot_change;t->context.observe_thunk=parent.observe_thunk;
  t->object=obj;t->stack_allocation=block;
  cars_store32(rt.base,top-8,end);cars_store32(rt.base,top-4,param);
  std::lock_guard lock(mutex);
  // An exited thread's Win32 handle keeps its exit code and signaled state.
  // Only the scheduler's host thread needs joining here.
  for(auto it=tasks.begin();it!=tasks.end();){
   auto& finished=*it->second;
   if(!finished.object->signaled){++it;continue;}
   finished.worker.join();
   rt.threads_by_tid.erase(it->first);
   rt.wait_trace_counts.erase(it->first);
#ifdef __ANDROID__
   samples.erase(it->first);
#endif
   it=tasks.erase(it);
  }
  if(tasks.size()>=64)throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
  if(!tasks.emplace(obj->tid,t).second)throw std::runtime_error("Duplicate AOT thread");
  rt.threads_by_tid[obj->tid]=obj;
  try{t->worker=std::thread([this,t]{worker(t);});}
  catch(...){tasks.erase(obj->tid);rt.threads_by_tid.erase(obj->tid);throw;}
 }
public:
 AotScheduler(Runtime& runtime,X86Context& main,u32 sentinel,
              std::function<void(const X86Context&)> observe={}):rt(runtime),end(sentinel),
  main_tid(cars_load32(rt.base,main.fs_base+0x24)),active(main_tid){
  main.memory_user=&rt;
  main.memory_mapped=[](void* user,u32 address,std::size_t bytes){
   const auto& runtime=*static_cast<Runtime*>(user);
   return !runtime.mapped||runtime.mapped(address,bytes);
  };
  auto t=std::make_shared<Task>();
  t->object=std::make_shared<Runtime::SyncObject>();t->object->thread=true;t->object->event=true;t->object->manual=true;t->object->tid=main_tid;
  t->last_run=Clock::now();
  tasks.emplace(main_tid,t);rt.threads_by_tid[main_tid]=t->object;
  rt.tls_tebs.insert(main.fs_base);
  rt.aot_cooperative=true;
  rt.spawn_thread=[this](X86Context& p,u32 entry,u32 param,u32 teb,u32 top,u32 block,std::shared_ptr<Runtime::SyncObject> obj){spawn(p,entry,param,teb,top,block,std::move(obj));};
  rt.sleep_thread=[this](X86Context& c,u32 ms){yield(c,ms);};
  rt.block_thread=[this](X86Context& c,Clock::time_point until,std::function<bool()> ready){park(c,until,std::move(ready));};
  // Called only by the active guest, before taking any HLE/audio mutex.
  rt.checkpoint_thread=[this,observe=std::move(observe)](X86Context& c){
   if(observe)observe(c);
   if(auto reason=stop_reason())throw GuestExit{static_cast<int>(reason)};
   const auto tid=cars_load32(rt.base,c.fs_base+0x24);
   const auto now=Clock::now();
   const auto slice=now-tasks.at(tid)->last_run;
   if(slice>=std::chrono::milliseconds(2)){
#ifdef __ANDROID__
    auto& sample=samples[tid];
    cars::perf::profile.sample(c.eip_atual);
    sample.add(tid,c.eip_atual,rt.presents,now);
    if(tid==main_tid&&rt.window&&rt.window->ease_main_cpu()){
     timespec t{};
     const auto cpu=clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t)?-1LL:t.tv_sec*1000000LL+t.tv_nsec/1000;
     const auto ms=share.pause_ms(std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count(),cpu);
     if(ms){sample.requested_ms+=ms;yield(c,ms);return;}
    }
#endif
    if(rt.trace&&slice>=std::chrono::milliseconds(100))
     std::fprintf(stderr,"[LONG-SLICE] tid=%u frame=%u ms=%lld next=0x%08X\n",tid,rt.presents,
        static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(slice).count()),c.eip_atual);
    yield(c,0);
   }
  };
  main.checkpoint_user=this;
  main.checkpoint=[](X86Context& c){
   auto* self=static_cast<AotScheduler*>(c.checkpoint_user);
   if(!self)return;
#ifdef __ANDROID__
   if(!self->rt.trace&&!self->rt.verify){
    if(self->poll_budget){--self->poll_budget;return;}
    self->poll_budget=15;
   }
#endif
   self->rt.checkpoint_thread(c);
  };
 }
 AotScheduler(const AotScheduler&)=delete;
 ~AotScheduler(){
  {std::lock_guard lock(mutex);closing=true;cv.notify_all();}
  for(auto& [id,t]:tasks)if(t->worker.joinable())t->worker.join();
  rt.spawn_thread={};rt.sleep_thread={};rt.checkpoint_thread={};rt.block_thread={};rt.aot_cooperative=false;
  rt.threads_by_tid.clear();
 }
 void run(X86Context& main){
  try{execute(main);}
  catch(const GuestThreadExit& e){main.eax=e.code;}
  main.checkpoint=nullptr;main.checkpoint_user=nullptr;
 }
};
}
