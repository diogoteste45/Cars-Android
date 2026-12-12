#include "aot_scheduler.hpp"
#include <iostream>
using namespace cars::hle;
static Runtime* runtime;
static constexpr u32 main_entry=0x401000,worker_entry=0x401100,short_entry=0x401200,end=0x7eff0000;
static std::shared_ptr<Runtime::SyncObject> done;
static unsigned released_stacks=0;
static constexpr u32 unmapped_entry=0x401300;
static void short_worker(X86Context& c,uint8_t* b){
 c.eax=cars_load32(b,c.esp+4);
 c.eip_atual=cars_load32(b,c.esp);
}
static void unmapped_worker(X86Context& c,uint8_t* b){
 (void)cars_load32(b,0x90000000u);
 c.eip_atual=end;
}
static void worker(X86Context& c,uint8_t* b){
 if(cars_load32(b,c.fs_base+0x24)!=12||cars_load32(b,c.esp+4)!=73)throw std::runtime_error("worker TEB/parameter");
 // Model an audio thread that never voluntarily sleeps while polling.
 cars_store32(b,0x100084,1);
 const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
 while(cars_load32(b,0x100084)!=2){
  runtime->checkpoint_thread(c);
  if(std::chrono::steady_clock::now()>deadline)throw std::runtime_error("polling thread starved main");
 }
 runtime->sleep_thread(c,1);
 cars_store32(b,0x100080,73);
 c.eax=73;c.eip_atual=cars_load32(b,c.esp);c.esp+=8;
}
static void main_fn(X86Context& c,uint8_t* b){
 runtime->spawn_thread(c,worker_entry,73,0x101000,0x202000,0,done);
 runtime->sleep_thread(c,0);
 if(cars_load32(b,0x100080))throw std::runtime_error("suspended worker executed");
 done->suspend=0;
 if(!runtime->checkpoint_thread)throw std::runtime_error("checkpoint not installed");
 runtime->sleep_thread(c,0);
 if(cars_load32(b,0x100084)!=1)throw std::runtime_error("main did not regain baton during polling");
 cars_store32(b,0x100084,2);
 while(!done->signaled)runtime->sleep_thread(c,1);
 if(done->exit_code!=73||cars_load32(b,0x100080)!=73)throw std::runtime_error("worker exit state");
 for(u32 iteration=1;iteration<=96;++iteration){
  const u32 tid=12+iteration*4;
  auto task=std::make_shared<Runtime::SyncObject>();
  task->tid=tid;task->thread=true;task->event=true;task->manual=true;
  cars_store32(b,0x101000+0x24,tid);
  runtime->spawn_thread(c,short_entry,iteration,0x101000,0x202000,iteration,task);
  while(!task->signaled)runtime->sleep_thread(c,0);
  if(task->exit_code!=iteration||released_stacks!=iteration)
   throw std::runtime_error("exited worker lost its status or retained its stack");
 }
 if(!done->signaled||done->exit_code!=73||runtime->threads_by_tid.contains(12))
  throw std::runtime_error("reaping changed an open guest thread handle");
 c.eax=84;c.eip_atual=cars_load32(b,c.esp);c.esp+=4;
}
int main(){try{
 GuestSpace mem;mem.map_rw(0x100000,0x2000);mem.map_rw(0x200000,0x2000);
 Runtime rt;runtime=&rt;rt.base=mem.base;
 Runtime::SyncObject audio;
 audio.signal_audio();
 const auto edge=audio.audio_edge_us.load();
 std::this_thread::sleep_for(std::chrono::milliseconds(1));
 audio.signal_audio();
 if(!audio.signaled||!edge||audio.audio_edge_us!=edge)
  throw std::runtime_error("repeated notification replaced first audio edge");
 audio.signaled=false;
 audio.signal_audio();
 if(audio.audio_edge_us<=edge)throw std::runtime_error("audio edge did not renew");
 X86Dispatch dispatch;rt.table=&dispatch;cars_register(dispatch,main_entry,&main_fn);cars_register(dispatch,worker_entry,&worker);
 cars_register(dispatch,short_entry,&short_worker);
 cars_register(dispatch,unmapped_entry,&unmapped_worker);
 rt.release_thread_stack=[](u32 block){if(block!=++released_stacks)throw std::runtime_error("wrong guest stack reclaimed");};
 rt.mapped=[&](u32 address,std::size_t bytes){return mem.mapped(address,bytes);};
#if !defined(__ANDROID__)
 dispatch.diagnostic_regions={{0x4500,0x4510},{0xfffffff0u,0x100000000ull}};
 if(cars_diagnostic_address(nullptr,0x4500)||cars_diagnostic_address(&dispatch,0x44ff)||
    !cars_diagnostic_address(&dispatch,0x4500)||!cars_diagnostic_address(&dispatch,0x450f)||
    cars_diagnostic_address(&dispatch,0x4510)||!cars_diagnostic_address(&dispatch,0xffffffffu))
  throw std::runtime_error("diagnostic interval boundaries");
#endif
 X86Context main;main.dispatch=&dispatch;main.fs_base=0x100000;main.esp=0x200ff0;main.eip_atual=main_entry;
 cars_store32(mem.base,main.fs_base+0x24,8);cars_store32(mem.base,0x101000+0x24,12);cars_store32(mem.base,main.esp,end);
 done=std::make_shared<Runtime::SyncObject>();done->tid=12;done->thread=true;done->event=true;done->manual=true;done->suspend=1;
 {AotScheduler scheduler(rt,main,end);scheduler.run(main);}
 if(main.eax!=84||main.eip_atual!=end||rt.aot_cooperative||rt.checkpoint_thread)throw std::runtime_error("main exit");
 X86Context fault;fault.dispatch=&dispatch;fault.fs_base=0x100000;fault.esp=0x200ff0;fault.eip_atual=unmapped_entry;
 bool caught=false;
 try{AotScheduler scheduler(rt,fault,end);scheduler.run(fault);}
 catch(const CarsGuestFault& e){
  caught=e.code==0xc0000005u&&e.address==unmapped_entry&&e.parameter_count==2&&
         e.parameters[0]==0&&e.parameters[1]==0x90000000u;
 }
 if(!caught)throw std::runtime_error("unmapped AOT load did not become a guest access violation");
 std::cout<<"AOT stackful scheduling: passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
