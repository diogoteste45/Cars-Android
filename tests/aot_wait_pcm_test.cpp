#include "aot_scheduler.hpp"
#include <iostream>
#include <vector>
#include <chrono>
using namespace cars::hle;
namespace cars::hle {
Runtime* g_rt;
u32 alloc_thunk(Runtime& r,X86Handler h){auto id=r.thunk;r.thunk+=16;cars_register(*r.table,id,h);return id;}
std::string lower(std::string s){for(auto& c:s)if(c>='A'&&c<='Z')c+=32;return s;}
}
using Clock=std::chrono::steady_clock;
constexpr u32 entry=0x401000,poll=0x401100,end=0x7eff0000,teb=0x100000,wt=0x101000;
constexpr u32 always=0x78000001,never=0x78000002,worker_handle=0x78000003,signal_handle=0x78000004;
static Clock::time_point deadline;
static std::shared_ptr<Runtime::SyncObject> worker_obj;
static bool concurrent;
static unsigned produced,observed,duplicates,polls;
static std::vector<u32> pcm;
static u32 call(X86Context& c,const char* api,std::initializer_list<u32> args){
 auto& r=*g_rt;const auto old=c.esp,ip=c.eip_atual;
 c.esp-=4*(args.size()+1);cars_store32(r.base,c.esp,ip);
 unsigned i=0;for(auto v:args)cars_store32(r.base,c.esp+4+4*i++,v);
 r.exports.at(std::string("kernel32.dll!")+api)(c,r.base);
 if(c.esp!=old||c.eip_atual!=ip)throw std::runtime_error("HLE stack imbalance");
 return c.eax;
}
static void audio(X86Context& c,std::uint8_t* b){
 cars_store32(b,0x100100,always);cars_store32(b,0x100104,never);
 // Test genuine blocking first; main signals it after a short sleep.
 if(call(c,"waitforsingleobject",{signal_handle,1000})!=0)throw std::runtime_error("blocking event failed");
 while(Clock::now()<deadline){
  if(call(c,"waitformultipleobjects",{2,0x100100,0,0xffffffffu})!=0)throw std::runtime_error("manual event wait");
  ++polls;
  if(observed<pcm.size()){
   const auto value=pcm[observed];if(observed&&value==pcm[observed-1])++duplicates;++observed;
  }
 }
 c.eax=0;c.eip_atual=end;
}
static void mainfn(X86Context& c,std::uint8_t*){
 if(concurrent)g_rt->spawn_thread(c,poll,0,wt,0x204000,0,worker_obj);
 deadline=Clock::now()+std::chrono::seconds(5);
 auto next=Clock::now();
 if(concurrent){g_rt->sleep_thread(c,10);if(!call(c,"setevent",{signal_handle}))throw std::runtime_error("signal failed");}
 while(Clock::now()<deadline){
  if(Clock::now()>=next){pcm.push_back(++produced);next+=std::chrono::milliseconds(10);}
  g_rt->sleep_thread(c,1);
 }
 if(concurrent&&call(c,"waitforsingleobject",{worker_handle,1000})!=0)throw std::runtime_error("thread join failed");
 c.eip_atual=end;
}
static unsigned run(bool with_worker){
 GuestSpace mem;mem.map_rw(teb,0x2000);mem.map_rw(0x200000,0x4000);
 Runtime rt;g_rt=&rt;rt.base=mem.base;rt.mapped=[&](u32 p,std::size_t n){return mem.mapped(p,n);};
 X86Dispatch table;rt.table=&table;cars_register(table,entry,&mainfn);cars_register(table,poll,&audio);init_win32(rt.exports);
 auto event=[](bool manual,bool ready){auto o=std::make_shared<Runtime::SyncObject>();o->event=true;o->manual=manual;o->signaled=ready;return o;};
 rt.sync_handles[always]=event(true,true);rt.sync_handles[never]=event(true,false);rt.sync_handles[signal_handle]=event(false,false);
 worker_obj=event(true,false);worker_obj->thread=true;worker_obj->tid=12;rt.sync_handles[worker_handle]=worker_obj;
 X86Context c;c.dispatch=&table;c.fs_base=teb;c.esp=0x200ff0;c.eip_atual=entry;c.block_end=end;
 cars_store32(mem.base,teb+0x24,8);cars_store32(mem.base,wt+0x24,12);
 concurrent=with_worker;produced=observed=duplicates=polls=0;pcm.clear();
 {AotScheduler scheduler(rt,c,end);scheduler.run(c);}
 if(with_worker&&(duplicates||polls==0||observed+3<produced||!worker_obj->signaled))throw std::runtime_error("PCM sequence or waiter progress failed");
 return produced;
}
int main(){try{auto solo=run(false);auto mixed=run(true);
 std::cout<<"5s solo="<<solo<<" mixed="<<mixed<<" observed="<<observed<<" duplicates="<<duplicates<<" polls="<<polls<<'\n';
 if(solo<450||mixed*100<solo*90)throw std::runtime_error("PCM producer below 90% solo paced throughput");
 return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
