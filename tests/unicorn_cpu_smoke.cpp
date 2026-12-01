#include "unicorn_cpu.hpp"
#include <iostream>
using namespace cars::hle;
static void sample_api(X86Context& c,std::uint8_t* b){
 if(cars_load32(b,c.esp+4)!=42||c.eax!=42)throw std::runtime_error("synthetic call registers/stack mismatch");
 c.eax=84;c.eip_atual=cars_load32(b,c.esp);c.esp+=8;
}
int main(){try{
 GuestSpace mem;mem.map_rw(0x400000,4096);mem.map_rw(0x200000,4096);mem.map_rw(0x100000,4096);
 constexpr u32 code=0x400000,teb=0x100000,api=0x7f000000,sentinel=0x7eff0000;
 // MOV EAX,FS:[0x18]; MOV EAX,[EAX+0x40]; PUSH EAX; MOV EDX,api; CALL EDX; RET
 const std::uint8_t instructions[]={0x64,0xa1,0x18,0,0,0,0x8b,0x40,0x40,0x50,0xba,0,0,0,0x7f,0xff,0xd2,0xc3};
 std::memcpy(mem.base+code,instructions,sizeof(instructions));
 cars_store32(mem.base,teb+0x18,teb);cars_store32(mem.base,teb+0x40,42);
 Runtime rt;rt.base=mem.base;rt.image_base=code;rt.image_size=4096;rt.thunk=api+16;
 rt.code_regions.push_back({".text",code,code+4096,{mem.base+code,4096}});
 X86Dispatch dispatch;cars_register(dispatch,api,&sample_api);rt.table=&dispatch;
 X86Context c;c.dispatch=&dispatch;c.fs_base=teb;c.esp=0x200ff0;cars_store32(mem.base,c.esp,sentinel);
 // Guest callback: MOV EAX,[ESP+4]; ADD EAX,1; RET 4.
 const std::uint8_t callback[]={0x8b,0x44,0x24,0x04,0x83,0xc0,0x01,0xc2,0x04,0x00};
 std::memcpy(mem.base+code+128,callback,sizeof(callback));
 UnicornCpu cpu(rt,mem,teb,sentinel);
 const std::array<u32,1> args{41};
 if(rt.guest_callback(c,code+128,args)!=42||c.esp!=0x200ff0)throw std::runtime_error("callback ABI mismatch");
 cpu.run(c,code);
 if(c.eax!=84||c.eip_atual!=sentinel||c.esp!=0x200ff4)throw std::runtime_error("synthetic return mismatch");
 // Two independently scheduled x86 stacks and FS descriptors.
 mem.base[code+256]=0x64;mem.base[code+257]=0xa1;
 const std::uint8_t worker[]={0x64,0xa1,0x40,0,0,0,0xa3,0x80,0x00,0x10,0x00,0xc2,4,0};
 std::memcpy(mem.base+code+256,worker,sizeof(worker));
 // Worker uses an already mapped separate TEB and shares only this test stack
 // after the first program has returned. Main starts a fresh short program.
 cars_store32(mem.base,teb+0x140,73);
 auto done=std::make_shared<Runtime::SyncObject>();
 done->thread=true;done->tid=12;
 // A separate TEB at 0x100100 remains inside the mapped test page.
 rt.spawn_thread(c,code+256,0,teb+0x100,0x200800,0,done);
 // Main performs a short API call; round-robin may finish main first, so
 // verify the worker via a second program which yields until its flag.
 const std::uint8_t main2[]={0xa1,0x80,0x00,0x10,0x00,0x85,0xc0,0x74,0xf7,0xc3};
 std::memcpy(mem.base+code+320,main2,sizeof(main2));
 c.esp=0x200ff0;cars_store32(mem.base,c.esp,sentinel);
 cpu.run(c,code+320);
 if(c.eax!=73||!done->signaled||done->exit_code!=73)throw std::runtime_error("worker TLS/FS/exit mismatch");
 std::cout<<"[UNICORN] synthetic PE32 CPU/HLE smoke passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
