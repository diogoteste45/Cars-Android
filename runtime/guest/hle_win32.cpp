#include "frame_profile.hpp"
#include "hle.hpp"
#include "seh.hpp"
#include <optional>
#include <utility>
#include <chrono>
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <locale.h>
#include <wctype.h>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <sys/sysinfo.h>
#if defined(CARS_HOST_SDL_AUDIO) && !defined(__ANDROID__)
#include <SDL.h>
#include <cmath>
#endif
#if defined(__ANDROID__) && defined(CARS_ANDROID_AUDIO)
#include <aaudio/AAudio.h>
#include <cmath>
#endif

#if defined(CARS_BINK_FFMPEG)
#include "parallel_ranges.hpp"
#include <fstream>
#include <condition_variable>
#include <exception>
#include <mutex>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
}
#endif
namespace cars::hle {
namespace {
Runtime& rt() { return *g_rt; }
u32 arg(X86Context& c, std::uint8_t* b, unsigned i) { return cars_load32(b, c.esp + 4 + 4 * i); }
void ret(X86Context& c, std::uint8_t* b, u32 eax, unsigned nargs) { c.eax = eax; c.eip_atual = cars_load32(b, c.esp); c.esp += 4 + 4 * nargs; }
std::string cstr(std::uint8_t* b, u32 a, std::size_t max = 256) {
    std::string s; for (std::size_t i = 0; i < max; ++i) { const char ch = char(b[std::uint32_t(a + i)]); if (!ch) return s; s += ch; }
    throw std::runtime_error("string do convidado sem terminador");
}
bool valid_buffer(u32 a,std::size_t n);
bool registry_string(std::uint8_t* b,u32 p,std::string& s);
std::string file_name(std::uint8_t* b,u32 a,bool wide);
void file_fail(X86Context&,std::uint8_t*,u32,unsigned,u32);
void create_window_ex(X86Context& c,std::uint8_t* b,bool wide){
    const auto cls=arg(c,b,1),name=arg(c,b,2),style=arg(c,b,3);
    std::string key,title;
    if(cls&&cls<=0xffff){
        for(const auto& [n,v]:rt().window_classes)if(v.atom==cls){key=n;break;}
    }else {
        if(!cls)return file_fail(c,b,87,12,0);
        if(wide){if(!valid_buffer(cls,2))return file_fail(c,b,87,12,0);key=file_name(b,cls,true);}
        else if(!registry_string(b,cls,key))return file_fail(c,b,87,12,0);
    }
    if(wide){if(name){if(!valid_buffer(name,2))return file_fail(c,b,87,12,0);title=file_name(b,name,true);}}
    else if(!registry_string(b,name,title))return file_fail(c,b,87,12,0);
    key=lower(key);
    const auto cl=rt().window_classes.find(key);
    const auto proc=cl==rt().window_classes.end()?0:cl->second.procedure;
    if(!proc&&key!="static")return file_fail(c,b,1407,12,0);
    if(proc&&!rt().guest_callback)throw std::runtime_error("CreateWindowExA: guest callback backend required");
    if(!rt().window)throw std::runtime_error("sem backend de janela");
    int x=static_cast<int>(arg(c,b,4)),y=static_cast<int>(arg(c,b,5)),w=static_cast<int>(arg(c,b,6)),h=static_cast<int>(arg(c,b,7));
    if(x==std::numeric_limits<int>::min())x=0;
    if(y==std::numeric_limits<int>::min())y=0;
    if(w==std::numeric_limits<int>::min())w=rt().desktop.width;
    if(h==std::numeric_limits<int>::min())h=rt().desktop.height;
    if(w<0||h<0)return file_fail(c,b,87,12,0);
    void* native=rt().window->create(title.c_str(),x,y,w,h);
    if(!native)return ret(c,b,0,12);
    const auto g=rt().next_hwnd;rt().next_hwnd+=4;
    rt().hwnds[g]=native;rt().window_titles[g]=title;rt().window_procs[g]=proc;
    rt().window_visible[g]=(style&0x10000000u)!=0;
    rt().window_minimized[g]=(style&0x20000000u)!=0;rt().window_dirty.insert(g);
    rt().window_rects[g]={static_cast<u32>(x),static_cast<u32>(y),static_cast<u32>(w),static_cast<u32>(h)};
    auto cleanup=[&](){if(rt().hwnds.contains(g)){rt().window->destroy(native);rt().hwnds.erase(g);}
        rt().window_titles.erase(g);rt().window_procs.erase(g);rt().window_visible.erase(g);rt().window_minimized.erase(g);rt().window_dirty.erase(g);rt().window_rects.erase(g);};
    if(proc){
        if(c.esp<48||!valid_buffer(c.esp-48,48)){cleanup();return file_fail(c,b,87,12,0);}
        auto callback_context=c;callback_context.esp-=48;
        const auto cs=callback_context.esp;
        const std::array<u32,12> fields{arg(c,b,11),arg(c,b,10),arg(c,b,9),arg(c,b,8),static_cast<u32>(h),static_cast<u32>(w),static_cast<u32>(y),static_cast<u32>(x),style,name,cls,arg(c,b,0)};
        for(unsigned i=0;i<fields.size();++i)cars_store32(b,cs+4*i,fields[i]);
        const auto send=[&](u32 msg,u32 lp){const std::array<u32,4> args{g,msg,0,lp};return rt().guest_callback(callback_context,proc,args);};
        try{
            if(!send(0x81,cs)){cleanup();return ret(c,b,0,12);}
            if(send(1,cs)==0xffffffffu){send(0x82,0);cleanup();return ret(c,b,0,12);}
        }catch(...){cleanup();throw;}
    }
    if(rt().trace)std::cerr<<"[WINDOW] created "<<key<<" "<<w<<"x"<<h<<" hwnd="<<g<<"\n";
    ret(c,b,g,12);
}
void CreateWindowExA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);create_window_ex(c,b,false);}
void CreateWindowExW(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);create_window_ex(c,b,true);}
void Sleep(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto ms=arg(c,b,0);
    if(rt().sleep_thread){ret(c,b,0,1);rt().sleep_thread(c,ms);return;}
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    if (rt().window) rt().window->pump();
    ret(c, b, 0, 1);
}
// Perfil de compatibilidade Win32 para jogos da época do Windows XP.
void GetVersionExA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const u32 buffer = arg(c, b, 0);
    const u32 size = buffer ? cars_load32(b, buffer) : 0;
    if (size != 148 && size != 156) {
        cars_store32(b, cars_fs_base(c) + 0x34, 87); // ERROR_INVALID_PARAMETER
        ret(c, b, 0, 1);
        return;
    }
    std::memset(b + buffer + 4, 0, size - 4);
    cars_store32(b, buffer + 4, 5);
    cars_store32(b, buffer + 8, 1);
    cars_store32(b, buffer + 12, 2600);
    cars_store32(b, buffer + 16, 2); // VER_PLATFORM_WIN32_NT
    constexpr char service_pack[] = "Service Pack 3";
    std::memcpy(b + buffer + 20, service_pack, sizeof(service_pack));
    if (size == 156) {
        cars_store_n(b, buffer + 148, 3, 2);
        cars_store_n(b, buffer + 152, 0x0100, 2); // VER_SUITE_SINGLEUSERTS
        b[buffer + 154] = 1; // VER_NT_WORKSTATION
    }
    if (rt().trace) std::cerr << "[CARS] GetVersionExA: Windows XP SP3, estrutura=" << size << '\n';
    ret(c, b, 1, 1);
}
void SetUnhandledExceptionFilter(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    // Register the process-wide guest callback and return its previous address.
    // Actual SEH delivery is a separate milestone; do not claim host exceptions are handled.
    const auto previous = rt().unhandled_exception_filter.exchange(arg(c, b, 0), std::memory_order_acq_rel);
    ret(c, b, previous, 1);
}
void RaiseException(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    CarsGuestFault fault(c.eip_atual,arg(c,b,0));
    fault.flags=arg(c,b,1)&1u;
    fault.parameter_count=std::min(arg(c,b,2),15u);
    const auto params=arg(c,b,3);
    if(fault.parameter_count&&(!params||!rt().mapped||!rt().mapped(params,4u*fault.parameter_count))){
        CarsGuestFault access(c.eip_atual,0xc0000005u);
        access.parameter_count=2;access.parameters[0]=0;access.parameters[1]=params;throw access;
    }
    for(unsigned i=0;i<fault.parameter_count;++i)fault.parameters[i]=cars_load32(b,params+4*i);
    // Typed guest exception; first/second pass SEH dispatch and unwind are still pending.
    throw fault;
}
void UnhandledExceptionFilter(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto ptr=arg(c,b,0);
    const auto filter=rt().unhandled_exception_filter.load(std::memory_order_acquire);
    if(filter){
        if(!rt().mapped||!rt().mapped(ptr,8))throw CarsGuestFault(c.eip_atual,0xc0000005u);
        const auto record=cars_load32(b,ptr),context=cars_load32(b,ptr+4);
        if(!rt().mapped(record,80)||!rt().mapped(context,716))throw CarsGuestFault(c.eip_atual,0xc0000005u);
        auto cb=cars_lookup(c,filter);
        if(!cb)x86_trap(c,c.eip_atual,"filtro SEH sem funcao recompilada");
        cb(c,b); // same stdcall signature, original guest return address and argument
        if(c.eax!=0&&c.eax!=1&&c.eax!=0xffffffffu)x86_trap(c,c.eip_atual,"disposicao de filtro SEH invalida");
        return;
    }
    ret(c,b,1,1); // no debugger/WER in the host: EXCEPTION_EXECUTE_HANDLER
}
void GetLastError(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    ret(c, b, cars_load32(b, cars_fs_base(c) + 0x34), 0);
}
void SetLastError(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    cars_store32(b, cars_fs_base(c) + 0x34, arg(c, b, 0));
    ret(c, b, 0, 1);
}
void fail(X86Context& c, std::uint8_t* b, u32 error, unsigned nargs) {
    cars_store32(b, cars_fs_base(c) + 0x34, error);
    ret(c, b, 0, nargs);
}
std::string basename(std::string name) {
    const auto separator = name.find_last_of("\\/");
    if (separator != std::string::npos) name.erase(0, separator + 1);
    return lower(std::move(name));
}
u32 find_module(const std::string& name) {
    if (name == basename(rt().image_name)) return rt().image_base;
    for (const auto& [handle, module] : rt().modules)
        if (module.name == name) return handle;
    return 0;
}
void GetModuleHandleA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto address = arg(c, b, 0);
    const auto handle = address ? find_module(basename(cstr(b, address))) : rt().image_base;
    if (!handle) return fail(c, b, 126, 1);
    if (rt().trace) std::cerr << "[CARS] GetModuleHandleA: 0x" << std::hex << handle << std::dec << '\n';
    ret(c, b, handle, 1);
}
void LoadLibraryA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto address = arg(c, b, 0);
    if (!address) return fail(c, b, 87, 1);
    auto name = basename(cstr(b, address));
    if (name.find('.') == std::string::npos) name += ".dll";
    auto handle = find_module(name);
    if (handle == rt().image_base) return ret(c, b, handle, 1);
    if (!handle) {
        const auto prefix = name + "!";
        const auto first = rt().exports.lower_bound(prefix);
        if (first == rt().exports.end() || !first->first.starts_with(prefix)) {
            if (rt().trace) std::cerr << "[CARS] LoadLibraryA: módulo sem HLE " << name << '\n';
            return fail(c, b, 126, 1);
        }
        handle = rt().next_module++;
        rt().modules.emplace(handle, Runtime::Module{std::move(name), 0});
    }
    ++rt().modules.at(handle).references;
    ret(c, b, handle, 1);
}
void FreeLibrary(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto handle = arg(c, b, 0);
    auto module = rt().modules.find(handle);
    if (module == rt().modules.end()) return fail(c, b, 6, 1);
    if (--module->second.references == 0) rt().modules.erase(module);
    ret(c, b, 1, 1);
}
void GetProcAddress(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto module = rt().modules.find(arg(c, b, 0));
    if (module == rt().modules.end()) return fail(c, b, 127, 2);
    const auto address = arg(c, b, 1);
    if (address <= 0xffff) return fail(c, b, 127, 2);
    const auto name = cstr(b, address);
    const auto key = module->second.name + "!" + lower(name);
    const auto exact = module->second.name + "!" + name;
    bool exported = exact == "d3d9.dll!Direct3DCreate9";
#define CARS_IMPORT(dll, function, argc, convention, handler) \
    exported = exported || exact == dll "!" #function;
#include "imports.def"
#undef CARS_IMPORT
    const auto handler = rt().exports.find(key);
    if (!exported || handler == rt().exports.end()) {
        if (rt().trace) std::cerr << "[CARS] GetProcAddress: export sem HLE " << exact << '\n';
        return fail(c, b, 127, 2);
    }
    auto [thunk, inserted] = rt().import_thunks.try_emplace(key, 0);
    if (inserted) thunk->second = alloc_thunk(rt(), handler->second);
    if (rt().trace) rt().api_labels.try_emplace(thunk->second, exact);
    ret(c, b, thunk->second, 2);
}
void GetModuleFileNameA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto handle = arg(c, b, 0);
    const auto output = arg(c, b, 1);
    const auto capacity = arg(c, b, 2);
    if (!output || !capacity) return fail(c, b, 122, 3);
    std::string path;
    if (!handle || handle == rt().image_base) path = rt().image_name;
    else {
        const auto module = rt().modules.find(handle);
        if (module == rt().modules.end()) return fail(c, b, 6, 3);
        path = "C:\\WINDOWS\\system32\\" + module->second.name;
    }
    if (capacity <= path.size()) {
        std::memcpy(b + output, path.data(), capacity); // truncamento do perfil XP
        return ret(c, b, capacity, 3);
    }
    std::memcpy(b + output, path.c_str(), path.size() + 1);
    ret(c, b, static_cast<u32>(path.size()), 3);
}
void GetCurrentProcess(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); ret(c, b, 0xffffffffu, 0); }
void GetCurrentThread(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); ret(c, b, 0xfffffffeu, 0); }
void GetCurrentProcessId(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    ret(c, b, cars_load32(b, cars_fs_base(c) + 0x20), 0);
}
void GetCurrentThreadId(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    ret(c, b, cars_load32(b, cars_fs_base(c) + 0x24), 0);
}
void GetCommandLineA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    ret(c, b, rt().command_line, 0);
}
void GetStartupInfoA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto address = arg(c, b, 0);
    if (!address) throw std::runtime_error("GetStartupInfoA: ponteiro nulo");
    constexpr u32 size = 68;
    std::memset(b + address, 0, size);
    cars_store32(b, address, size);
    ret(c, b, 0, 1);
}
constexpr u32 heap_zero_memory = 8;
constexpr u32 heap_in_place = 16;
void check_heap_flags(u32 flags, u32 allowed, const char* api) {
    if (flags & ~allowed) throw std::runtime_error(std::string(api) + ": flags de heap sem suporte");
}
u32 heap_capacity(u32 size) {
    if (size > rt().heap_arena_end - rt().heap_arena_begin) return 0;
    return (std::max(size, 1u) + 7) & ~7u;
}
void heap_add_range(u32 addr,u32 size) {
    if(!size)return;
    auto [i,ok]=rt().heap_free_ranges.emplace(addr,size);
    if(!ok)throw std::runtime_error("duplicate heap free range");
    rt().heap_free_sizes.emplace(size,addr);
}
void heap_remove_range(std::map<u32,u32>::iterator it) {
    rt().heap_free_sizes.erase({it->second,it->first});
    rt().heap_free_ranges.erase(it);
}
void heap_init_index() {
    if(rt().heap_index_initialized)return;
    u32 pos=rt().heap_arena_begin;
    for(const auto& [addr,block]:rt().heap_blocks){
        if(addr<pos||addr>rt().heap_arena_end||block.capacity>rt().heap_arena_end-addr)
            throw std::runtime_error("invalid initial heap layout");
        heap_add_range(pos,addr-pos);
        rt().heap_used[block.owner]+=block.capacity;
        pos=addr+block.capacity;
    }
    heap_add_range(pos,rt().heap_arena_end-pos);
    rt().heap_index_initialized=true;
}
bool heap_has_room(u32 owner,u32 capacity,u32 credit=0) {
    heap_init_index();
    auto limit=rt().heap_limits.find(owner);
    if(limit==rt().heap_limits.end()||!capacity)return false;
    if(!limit->second)return true;
    const auto used=rt().heap_used[owner];
    return used>=credit&&used-credit+capacity<=limit->second;
}
// Lookup does not reserve; heap_insert_block reserves the selected range.
u32 find_heap_gap(u32 capacity) {
    heap_init_index();
    if(!capacity)return 0;
    auto it=rt().heap_free_sizes.lower_bound({capacity,0});
    return it==rt().heap_free_sizes.end()?0:it->second;
}
bool heap_take_range(u32 addr,u32 size) {
    if(!size)return true;
    auto it=rt().heap_free_ranges.upper_bound(addr);
    if(it==rt().heap_free_ranges.begin())return false;
    --it;
    const u32 first=it->first,n=it->second;
    if(addr-first>n||size>n-(addr-first))return false;
    heap_remove_range(it);
    heap_add_range(first,addr-first);
    heap_add_range(addr+size,n-(addr-first)-size);
    return true;
}
void heap_return_range(u32 addr,u32 size) {
    if(!size)return;
    auto right=rt().heap_free_ranges.lower_bound(addr);
    if(right!=rt().heap_free_ranges.begin()){
        auto left=std::prev(right);
        if(left->first+left->second>addr)throw std::runtime_error("overlapping heap free");
        if(left->first+left->second==addr){
            addr=left->first;size+=left->second;heap_remove_range(left);
        }
    }
    if(right!=rt().heap_free_ranges.end()){
        if(addr+size>right->first)throw std::runtime_error("overlapping heap free");
        if(addr+size==right->first){size+=right->second;heap_remove_range(right);}
    }
    heap_add_range(addr,size);
}
void heap_insert_block(u32 addr,Runtime::HeapBlock block) {
    heap_init_index();
    if(!heap_take_range(addr,block.capacity))throw std::runtime_error("heap allocation outside free range");
    if(!rt().heap_blocks.emplace(addr,block).second)throw std::runtime_error("duplicate heap allocation");
    rt().heap_used[block.owner]+=block.capacity;
}
void heap_erase_block(std::map<u32,Runtime::HeapBlock>::iterator it) {
    heap_init_index();
    const auto addr=it->first;
    const auto block=it->second;
    rt().heap_blocks.erase(it);
    rt().heap_used.at(block.owner)-=block.capacity;
    heap_return_range(addr,block.capacity);
}
void GetProcessHeap(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); ret(c, b, Runtime::process_heap, 0); }
void HeapCreate(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    check_heap_flags(arg(c, b, 0), 1, "HeapCreate");
    const auto initial = arg(c, b, 1), maximum = arg(c, b, 2);
    if (maximum && initial > maximum) return fail(c, b, 87, 3);
    if (initial > rt().heap_arena_end - rt().heap_arena_begin) return fail(c, b, 8, 3);
    const auto handle = rt().next_heap++;
    rt().heap_limits.emplace(handle, maximum);
    ret(c, b, handle, 3);
}
void HeapDestroy(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto owner = arg(c, b, 0);
    if (owner == Runtime::process_heap || !rt().heap_limits.erase(owner)) return fail(c, b, 6, 1);
    heap_init_index();
    for(auto it=rt().heap_blocks.begin();it!=rt().heap_blocks.end();){
        if(it->second.owner==owner){auto old=it++;heap_erase_block(old);}else ++it;
    }
    rt().heap_used.erase(owner);
    ret(c, b, 1, 1);
}
void HeapAlloc(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto owner = arg(c, b, 0), flags = arg(c, b, 1), size = arg(c, b, 2);
    check_heap_flags(flags, 1 | heap_zero_memory, "HeapAlloc");
    const auto capacity = heap_capacity(size);
    const auto address = heap_has_room(owner, capacity) ? find_heap_gap(capacity) : 0;
    if (address) {
        heap_insert_block(address, Runtime::HeapBlock{owner, capacity, size});
        if (flags & heap_zero_memory) std::memset(b + address, 0, size);
    }
    if(!address&&rt().trace)std::cerr<<"[HEAP] allocation failed owner="<<owner<<" bytes="<<size<<" active="<<rt().heap_blocks.size()<<"\n";
    ret(c, b, address, 3);
}
void HeapFree(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto owner = arg(c, b, 0), flags = arg(c, b, 1), address = arg(c, b, 2);
    check_heap_flags(flags, 1, "HeapFree");
    const auto block = rt().heap_blocks.find(address);
    if (block == rt().heap_blocks.end() || block->second.owner != owner) return fail(c, b, 87, 3);
    heap_erase_block(block);
    ret(c, b, 1, 3);
}
void HeapSize(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto owner = arg(c, b, 0), flags = arg(c, b, 1), address = arg(c, b, 2);
    check_heap_flags(flags, 1, "HeapSize");
    const auto block = rt().heap_blocks.find(address);
    if (block == rt().heap_blocks.end() || block->second.owner != owner) {
        cars_store32(b, cars_fs_base(c) + 0x34, 87);
        return ret(c, b, 0xffffffffu, 3);
    }
    ret(c, b, block->second.size, 3);
}
void HeapReAlloc(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto owner = arg(c, b, 0), flags = arg(c, b, 1);
    const auto address = arg(c, b, 2), size = arg(c, b, 3);
    check_heap_flags(flags, 1 | heap_zero_memory | heap_in_place, "HeapReAlloc");
    auto block = rt().heap_blocks.find(address);
    if (block == rt().heap_blocks.end() || block->second.owner != owner) return ret(c, b, 0, 4);
    const auto old = block->second;
    const auto capacity = heap_capacity(size);
    if (!heap_has_room(owner, capacity, old.capacity)) return ret(c, b, 0, 4);
    const auto next = std::next(block);
    const auto end = next == rt().heap_blocks.end() ? rt().heap_arena_end : next->first;
    auto destination = address;
    if (capacity > end - address) {
        destination = flags & heap_in_place ? 0 : find_heap_gap(capacity);
        if (!destination) return ret(c, b, 0, 4);
        std::memcpy(b + destination, b + address, old.size);
        heap_insert_block(destination, Runtime::HeapBlock{owner, capacity, size});
        heap_erase_block(block);
    } else {
        if(capacity>old.capacity){
            if(!heap_take_range(address+old.capacity,capacity-old.capacity))
                throw std::runtime_error("heap resize index mismatch");
        }else if(capacity<old.capacity)heap_return_range(address+capacity,old.capacity-capacity);
        rt().heap_used[owner]=rt().heap_used[owner]-old.capacity+capacity;
        block->second = {owner, capacity, size};
    }
    if ((flags & heap_zero_memory) && size > old.size)
        std::memset(b + destination + old.size, 0, size - old.size);
    ret(c, b, destination, 4);
}
std::shared_ptr<Runtime::CriticalSection> critical_at(u32 address) {
    std::lock_guard guard(rt().critical_sections_mutex);
    const auto found = rt().critical_sections.find(address);
    if (found == rt().critical_sections.end())
        throw std::runtime_error("Seção crítica convidada não inicializada");
    return found->second;
}
void initialize_critical(std::uint8_t* b, u32 address, u32 spin_count) {
    if (!address) throw std::runtime_error("Endereço nulo para seção crítica");
    std::lock_guard guard(rt().critical_sections_mutex);
    if (rt().critical_sections.contains(address))
        throw std::runtime_error("Seção crítica convidada já inicializada");
    rt().critical_sections.emplace(address, std::make_shared<Runtime::CriticalSection>());
    std::memset(b + address, 0, 24);
    cars_store32(b, address + 4, 0xffffffffu);
    cars_store32(b, address + 20, spin_count);
}
void InitializeCriticalSection(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    initialize_critical(b, arg(c, b, 0), 0);
    ret(c, b, 0, 1);
}
void InitializeCriticalSectionAndSpinCount(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    initialize_critical(b, arg(c, b, 0), arg(c, b, 1));
    ret(c, b, 1, 2);
}
void EnterCriticalSection(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto address = arg(c, b, 0);
    const auto owner = cars_load32(b, cars_fs_base(c) + 0x24);
    auto section = critical_at(address);
    if(rt().aot_cooperative){
        while(section->depth&&section->owner!=owner)rt().sleep_thread(c,1);
        section->owner=owner;++section->depth;
        cars_store32(b,address+4,section->depth-1);
        cars_store32(b,address+8,section->depth);cars_store32(b,address+12,owner);
        return ret(c,b,0,1);
    }
    if(rt().defer_wait&&section->depth&&section->owner!=owner){
        rt().defer_wait(c,0xffffffffu);return;
    }
    section->mutex.lock();
    section->owner = owner;
    ++section->depth;
    cars_store32(b, address + 4, section->depth - 1);
    cars_store32(b, address + 8, section->depth);
    cars_store32(b, address + 12, owner);
    ret(c, b, 0, 1);
}
void LeaveCriticalSection(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto address = arg(c, b, 0);
    auto section = critical_at(address);
    if(rt().aot_cooperative){
        if(!section->depth||section->owner!=cars_load32(b,cars_fs_base(c)+0x24))
            throw std::runtime_error("LeaveCriticalSection without guest ownership");
        if(!--section->depth)section->owner=0;
        cars_store32(b,address+4,section->depth-1);cars_store32(b,address+8,section->depth);cars_store32(b,address+12,section->owner);
        return ret(c,b,0,1);
    }
    std::unique_lock guard(section->mutex, std::try_to_lock);
    if (!guard || !section->depth || section->owner != cars_load32(b, cars_fs_base(c) + 0x24))
        throw std::runtime_error("LeaveCriticalSection sem posse da seção");
    if (!--section->depth) section->owner = 0;
    cars_store32(b, address + 4, section->depth - 1);
    cars_store32(b, address + 8, section->depth);
    cars_store32(b, address + 12, section->owner);
    section->mutex.unlock(); // solta uma aquisição de Enter; o guard solta o try_lock
    ret(c, b, 0, 1);
}
void DeleteCriticalSection(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto address = arg(c, b, 0);
    auto section = critical_at(address);
    std::unique_lock guard(section->mutex, std::try_to_lock);
    if (!guard || section->depth) throw std::runtime_error("DeleteCriticalSection com seção ocupada");
    std::lock_guard registry(rt().critical_sections_mutex);
    rt().critical_sections.erase(address);
    std::memset(b + address, 0, 24);
    ret(c, b, 0, 1);
}
u32 ansi_to_utf16(std::uint8_t ch) {
    static constexpr u32 special[] = {
        0x20ac, 0x81, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
        0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8d, 0x017d, 0x8f,
        0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
        0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x9d, 0x017e, 0x0178};
    return ch >= 0x80 && ch < 0xa0 ? special[ch - 0x80] : ch;
}
void environment_strings(X86Context& c, std::uint8_t* b, bool wide) {
    std::string raw;
    for (const auto& [name, value] : rt().environment) {
        raw += name + "=" + value;
        raw.push_back('\0');
    }
    if (raw.empty()) raw.push_back('\0');
    raw.push_back('\0');
    if (raw.size() > (rt().heap_arena_end - rt().heap_arena_begin) / (wide ? 2u : 1u))
        return fail(c, b, 8, 0);
    const auto bytes = static_cast<u32>(raw.size() * (wide ? 2 : 1));
    const auto capacity = heap_capacity(bytes);
    const auto address = find_heap_gap(capacity);
    if (!address) return fail(c, b, 8, 0);
    heap_insert_block(address, Runtime::HeapBlock{Runtime::process_heap, capacity, bytes});
    rt().environment_blocks.emplace(address, wide);
    if (wide) {
        for (u32 i = 0; i < raw.size(); ++i)
            cars_store_n(b, address + i * 2, ansi_to_utf16(static_cast<std::uint8_t>(raw[i])), 2);
    } else {
        std::memcpy(b + address, raw.data(), bytes);
    }
    ret(c, b, address, 0);
}
void GetEnvironmentStrings(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); environment_strings(c, b, false); }
void GetEnvironmentStringsW(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); environment_strings(c, b, true); }
void free_environment_strings(X86Context& c, std::uint8_t* b, bool wide) {
    const auto address = arg(c, b, 0);
    const auto block = rt().environment_blocks.find(address);
    if (block == rt().environment_blocks.end() || block->second != wide) return fail(c, b, 87, 1);
    rt().environment_blocks.erase(block);
    if(auto h=rt().heap_blocks.find(address);h!=rt().heap_blocks.end())heap_erase_block(h);
    ret(c, b, 1, 1);
}
void FreeEnvironmentStringsA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); free_environment_strings(c, b, false); }
void FreeEnvironmentStringsW(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); free_environment_strings(c, b, true); }
void SetEnvironmentVariableA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto name_address = arg(c, b, 0);
    const auto value = arg(c, b, 1);
    if (!name_address) return fail(c, b, 87, 2);
    auto name = cstr(b, name_address, 32767);
    if (name.empty() || name.find('=') != std::string::npos) return fail(c, b, 87, 2);
    for (auto& ch : name) if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
    if (value) rt().environment.insert_or_assign(name, cstr(b, value, 32767));
    else if (!rt().environment.erase(name)) return fail(c, b, 203, 2);
    ret(c, b, 1, 2);
}
constexpr u32 teb_tls_slots = 0xe10;
void TlsAlloc(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    std::lock_guard guard(rt().tls_mutex);
    rt().tls_tebs.insert(cars_fs_base(c));
    for (u32 i = 0; i < rt().tls_slots.size(); ++i) {
        if (rt().tls_slots.test(i)) continue;
        rt().tls_slots.set(i);
        for (const auto teb : rt().tls_tebs) cars_store32(b, teb + teb_tls_slots + i * 4, 0);
        return ret(c, b, i, 0);
    }
    cars_store32(b, cars_fs_base(c) + 0x34, 8);
    ret(c, b, 0xffffffffu, 0);
}
void TlsFree(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    std::lock_guard guard(rt().tls_mutex);
    const auto index = arg(c, b, 0);
    if (index >= rt().tls_slots.size() || !rt().tls_slots.test(index)) return fail(c, b, 87, 1);
    rt().tls_slots.reset(index);
    for (const auto teb : rt().tls_tebs) cars_store32(b, teb + teb_tls_slots + index * 4, 0);
    ret(c, b, 1, 1);
}
void TlsGetValue(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    // Cooperative guests already own the scheduler baton. The scheduler
    // registers the main TEB and CreateThread registers each child.
    auto& runtime=rt();
    std::unique_lock guard(runtime.tls_mutex,std::defer_lock);
    if (!runtime.aot_cooperative) guard.lock();
    const auto index = arg(c, b, 0);
    if (index >= rt().tls_slots.size() || !rt().tls_slots.test(index)) return fail(c, b, 87, 1);
    const auto teb = cars_fs_base(c);
    if (!runtime.aot_cooperative) runtime.tls_tebs.insert(teb);
    cars_store32(b, teb + 0x34, 0);
    ret(c, b, cars_load32(b, teb + teb_tls_slots + index * 4), 1);
}
void TlsSetValue(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    std::lock_guard guard(rt().tls_mutex);
    const auto index = arg(c, b, 0);
    if (index >= rt().tls_slots.size() || !rt().tls_slots.test(index)) return fail(c, b, 87, 2);
    const auto teb = cars_fs_base(c);
    rt().tls_tebs.insert(teb);
    cars_store32(b, teb + teb_tls_slots + index * 4, arg(c, b, 1));
    ret(c, b, 1, 2);
}
void GetStdHandle(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto index = 0xfffffff6u - arg(c, b, 0);
    if (index >= rt().std_handles.size()) {
        cars_store32(b, cars_fs_base(c) + 0x34, 87);
        return ret(c, b, 0xffffffffu, 1);
    }
    ret(c, b, rt().std_handles[index], 1);
}
void SetStdHandle(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto index = 0xfffffff6u - arg(c, b, 0);
    if (index >= rt().std_handles.size()) return fail(c, b, 87, 2);
    rt().std_handles[index] = arg(c, b, 1);
    ret(c, b, 1, 2);
}
int guest_fd(u32 handle);
void GetFileType(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto fd = guest_fd(arg(c,b,0));
    if(fd<0)return fail(c,b,6,1);
    struct stat info {};
    if (fstat(static_cast<int>(fd), &info) != 0) return fail(c, b, 6, 1);
    const auto mode = info.st_mode;
    const u32 type = S_ISREG(mode) || S_ISBLK(mode) ? 1 :
                     S_ISCHR(mode) ? 2 : S_ISFIFO(mode) || S_ISSOCK(mode) ? 3 : 0;
    cars_store32(b, cars_fs_base(c) + 0x34, 0);
    ret(c, b, type, 1);
}
// A contagem fixa de handles só existia no DOS; no Win32 o valor solicitado é retornado.
void SetHandleCount(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); ret(c, b, arg(c, b, 0), 1); }
void store_u64(std::uint8_t* b, u32 address, std::uint64_t value) {
    cars_store32(b, address, static_cast<u32>(value));
    cars_store32(b, address + 4, static_cast<u32>(value >> 32));
}
using ticks_100ns = std::chrono::duration<std::int64_t, std::ratio<1, 10000000>>;
void QueryPerformanceCounter(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto output = arg(c, b, 0);
    if (!output) return fail(c, b, 87, 1);
#if defined(__ANDROID__)
    // Only back off in a dense polling burst from one return site.
    // Always sample the real counter after sleeping.
    if(rt().aot_cooperative&&!rt().verify&&!rt().trace&&!rt().missing_collector){
        using Clock=std::chrono::steady_clock;
        static thread_local u32 site=0,burst=0;
        static thread_local Clock::time_point start{};
        const auto caller=cars_load32(b,c.esp);
        const auto now=Clock::now();
        if(!burst||site!=caller||now-start>std::chrono::microseconds(500)){
            site=caller;start=now;burst=1;
        }else if(++burst==64){
            burst=0;
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
    }
#endif
    const auto elapsed = std::chrono::steady_clock::now() - rt().boot_time;
    store_u64(b, output, std::chrono::duration_cast<ticks_100ns>(elapsed).count());
    ret(c, b, 1, 1);
}
void QueryPerformanceFrequency(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto output = arg(c, b, 0);
    if (!output) return fail(c, b, 87, 1);
    store_u64(b, output, 10000000);
    ret(c, b, 1, 1);
}
void GetTickCount(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto elapsed = std::chrono::steady_clock::now() - rt().boot_time;
    ret(c, b, static_cast<u32>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()), 0);
}
void timeGetTime(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); GetTickCount(c, b); }
void GetSystemTimeAsFileTime(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto output = arg(c, b, 0);
    if (!output) throw std::runtime_error("GetSystemTimeAsFileTime: ponteiro nulo");
    const auto unix_time = std::chrono::system_clock::now().time_since_epoch();
    constexpr std::uint64_t windows_epoch = 116444736000000000ull;
    store_u64(b, output, windows_epoch + std::chrono::duration_cast<ticks_100ns>(unix_time).count());
    ret(c, b, 0, 1);
}
void system_time(X86Context& c, std::uint8_t* b, bool local) {
    const auto output = arg(c, b, 0);
    if (!output) throw std::runtime_error("SYSTEMTIME: ponteiro nulo");
    const auto now = std::chrono::system_clock::now();
    const auto second = std::chrono::floor<std::chrono::seconds>(now);
    const auto unix_seconds = std::chrono::system_clock::to_time_t(second);
    std::tm value{};
    if (!(local ? localtime_r(&unix_seconds, &value) : gmtime_r(&unix_seconds, &value)))
        throw std::runtime_error("Falha ao obter horário do sistema convidado");
    const u32 fields[] = {
        static_cast<u32>(value.tm_year + 1900), static_cast<u32>(value.tm_mon + 1),
        static_cast<u32>(value.tm_wday), static_cast<u32>(value.tm_mday),
        static_cast<u32>(value.tm_hour), static_cast<u32>(value.tm_min),
        static_cast<u32>(value.tm_sec), static_cast<u32>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now - second).count())};
    for (u32 i = 0; i < 8; ++i) cars_store_n(b, output + i * 2, fields[i], 2);
    ret(c, b, 0, 1);
}
void GetSystemTime(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); system_time(c, b, false); }
void GetLocalTime(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); system_time(c, b, true); }
u32 code_page(u32 value) {
    return value == 0 || value == 3 ? 1252 : value == 1 ? 437 : value;
}
bool supported_code_page(u32 value) { return value == 1252 || value == 437; }
u32 decode_byte(u32 page, std::uint8_t byte) {
    static constexpr std::uint16_t oem[] = {
        0xc7, 0xfc, 0xe9, 0xe2, 0xe4, 0xe0, 0xe5, 0xe7, 0xea, 0xeb, 0xe8, 0xef,
        0xee, 0xec, 0xc4, 0xc5, 0xc9, 0xe6, 0xc6, 0xf4, 0xf6, 0xf2, 0xfb, 0xf9,
        0xff, 0xd6, 0xdc, 0xa2, 0xa3, 0xa5, 0x20a7, 0x192, 0xe1, 0xed, 0xf3, 0xfa,
        0xf1, 0xd1, 0xaa, 0xba, 0xbf, 0x2310, 0xac, 0xbd, 0xbc, 0xa1, 0xab, 0xbb,
        0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557,
        0x255d, 0x255c, 0x255b, 0x2510, 0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f,
        0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559,
        0x2558, 0x2552, 0x2553, 0x256b, 0x256a, 0x2518, 0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580,
        0x3b1, 0xdf, 0x393, 0x3c0, 0x3a3, 0x3c3, 0xb5, 0x3c4, 0x3a6, 0x398, 0x3a9, 0x3b4,
        0x221e, 0x3c6, 0x3b5, 0x2229, 0x2261, 0xb1, 0x2265, 0x2264, 0x2320, 0x2321, 0xf7, 0x2248,
        0xb0, 0x2219, 0xb7, 0x221a, 0x207f, 0xb2, 0x25a0, 0xa0
    };
    if (page == 1252) return ansi_to_utf16(byte);
    return byte < 128 ? byte : oem[byte - 128];
}
void GetACP(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); ret(c, b, 1252, 0); }
void GetOEMCP(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); ret(c, b, 437, 0); }
void IsValidCodePage(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    ret(c, b, supported_code_page(arg(c, b, 0)), 1);
}
void GetCPInfo(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto output = arg(c, b, 1);
    if (!supported_code_page(code_page(arg(c, b, 0))) || !output) return fail(c, b, 87, 2);
    std::memset(b + output, 0, 20);
    cars_store32(b, output, 1);
    b[output + 4] = '?';
    ret(c, b, 1, 2);
}
u32 conversion_length(std::uint8_t* b, u32 input, std::int32_t limit, u32 unit) {
    if (limit > 0) return static_cast<u32>(limit);
    for (u32 i = 0; i < static_cast<u32>(std::numeric_limits<std::int32_t>::max()); ++i)
        if (!cars_load_n(b, input + unit * i, unit)) return i + 1;
    throw std::runtime_error("String para conversão sem terminador");
}
void MultiByteToWideChar(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto page = code_page(arg(c, b, 0));
    const auto flags = arg(c, b, 1), input = arg(c, b, 2), output = arg(c, b, 4);
    const auto count = static_cast<std::int32_t>(arg(c, b, 3));
    const auto capacity = static_cast<std::int32_t>(arg(c, b, 5));
    if (!supported_code_page(page)) return fail(c, b, 87, 6);
    if (flags & ~9u)
        throw std::runtime_error("MultiByteToWideChar: flags de conversão ainda sem suporte");
    if (!input || count == 0 || count < -1 || capacity < 0 ||
        (capacity && (!output || input == output))) return fail(c, b, 87, 6);
    const auto length = conversion_length(b, input, count, 1);
    if (!capacity) return ret(c, b, length, 6);
    if (length > static_cast<u32>(capacity)) return fail(c, b, 122, 6);
    for (u32 i = 0; i < length; ++i)
        cars_store_n(b, output + i * 2, decode_byte(page, b[input + i]), 2);
    ret(c, b, length, 6);
}
void WideCharToMultiByte(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto page = code_page(arg(c, b, 0));
    const auto flags = arg(c, b, 1), input = arg(c, b, 2), output = arg(c, b, 4);
    const auto count = static_cast<std::int32_t>(arg(c, b, 3));
    const auto capacity = static_cast<std::int32_t>(arg(c, b, 5));
    const auto fallback = arg(c, b, 6), substituted = arg(c, b, 7);
    if (!supported_code_page(page)) return fail(c, b, 87, 8);
    if (flags & ~0x400u)
        throw std::runtime_error("WideCharToMultiByte: flags de conversão ainda sem suporte");
    if (!input || count == 0 || count < -1 || capacity < 0 ||
        (capacity && (!output || input == output))) return fail(c, b, 87, 8);
    const auto length = conversion_length(b, input, count, 2);
    if (capacity && length > static_cast<u32>(capacity)) return fail(c, b, 122, 8);
    bool used_default = false;
    for (u32 i = 0; i < length; ++i) {
        const auto value = cars_load_n(b, input + i * 2, 2);
        u32 encoded = value;
        if (value >= 128) {
            encoded = 128;
            while (encoded < 256 && decode_byte(page, static_cast<std::uint8_t>(encoded)) != value)
                ++encoded;
        }
        if (encoded == 256) {
            used_default = true;
            encoded = fallback ? b[fallback] : '?';
        }
        if (capacity) b[output + i] = static_cast<std::uint8_t>(encoded);
    }
    if (substituted) cars_store32(b, substituted, used_default);
    ret(c, b, length, 8);
}
locale_t character_locale() {
    struct Locale {
        locale_t value = newlocale(LC_CTYPE_MASK, "C.UTF-8", nullptr);
        ~Locale() { if (value) freelocale(value); }
    };
    static const Locale locale;
    if (!locale.value) throw std::runtime_error("Locale C.UTF-8 indisponível para classificação Win32");
    return locale.value;
}
bool supported_locale(u32 lcid) {
    return lcid == 0 || lcid == 0x409 || lcid == 0x400 || lcid == 0x800 || lcid == 0x7f;
}
u32 ctype1(u32 ch) {
    const auto l = character_locale();
    u32 flags = 0;
    if (iswupper_l(ch, l)) flags |= 1;
    if (iswlower_l(ch, l)) flags |= 2;
    if (iswdigit_l(ch, l)) flags |= 4;
    if (iswspace_l(ch, l)) flags |= 8;
    if (iswpunct_l(ch, l)) flags |= 0x10;
    if (iswcntrl_l(ch, l)) flags |= 0x20;
    if (iswblank_l(ch, l)) flags |= 0x40;
    if (iswxdigit_l(ch, l)) flags |= 0x80;
    if (iswalpha_l(ch, l)) flags |= 0x100;
    if (ch < 256 || iswprint_l(ch, l) || iswcntrl_l(ch, l)) flags |= 0x200;
    return flags;
}
void get_string_type(X86Context& c, std::uint8_t* b, bool wide) {
    const unsigned offset = wide ? 0 : 1;
    if (!wide && !supported_locale(arg(c, b, 0))) return fail(c, b, 87, 5);
    if (arg(c, b, offset) != 1) throw std::runtime_error("GetStringType: apenas CT_CTYPE1 é suportado");
    const auto input = arg(c, b, offset + 1), output = arg(c, b, offset + 3);
    const auto count = static_cast<std::int32_t>(arg(c, b, offset + 2));
    const unsigned nargs = 4 + offset;
    if (!input || !output || input == output || count == 0 || count < -1)
        return fail(c, b, 87, nargs);
    const auto length = conversion_length(b, input, count, wide ? 2 : 1);
    for (u32 i = 0; i < length; ++i) {
        const auto value = wide ? cars_load_n(b, input + i * 2, 2) : ansi_to_utf16(b[input + i]);
        cars_store_n(b, output + i * 2, ctype1(value), 2);
    }
    ret(c, b, 1, nargs);
}
void GetStringTypeA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); get_string_type(c, b, false); }
void GetStringTypeW(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); get_string_type(c, b, true); }
void map_string(X86Context& c, std::uint8_t* b, bool wide) {
    if (!supported_locale(arg(c, b, 0))) return fail(c, b, 87, 6);
    const auto flags = arg(c, b, 1) & ~0x40000000u; // LOCALE_USE_CP_ACP
    if (flags != 0x100 && flags != 0x200)
        throw std::runtime_error("LCMapString: mapeamento além de maiúsculas/minúsculas sem suporte");
    const auto input = arg(c, b, 2), output = arg(c, b, 4);
    const auto count = static_cast<std::int32_t>(arg(c, b, 3));
    const auto capacity = static_cast<std::int32_t>(arg(c, b, 5));
    if (!input || count == 0 || count < -1 || capacity < 0 || (capacity && !output))
        return fail(c, b, 87, 6);
    const auto length = conversion_length(b, input, count, wide ? 2 : 1);
    if (!capacity) return ret(c, b, length, 6);
    if (length > static_cast<u32>(capacity)) return fail(c, b, 122, 6);
    const auto locale = character_locale();
    for (u32 i = 0; i < length; ++i) {
        const auto value = wide ? cars_load_n(b, input + i * 2, 2) : ansi_to_utf16(b[input + i]);
        const auto mapped = flags == 0x100 ? towlower_l(value, locale) : towupper_l(value, locale);
        if (wide) {
            cars_store_n(b, output + i * 2, mapped <= 0xffff ? mapped : value, 2);
        } else if (mapped < 128) {
            b[output + i] = static_cast<std::uint8_t>(mapped);
        } else {
            unsigned byte = 128;
            while (byte < 256 && ansi_to_utf16(static_cast<std::uint8_t>(byte)) != mapped) ++byte;
            b[output + i] = byte < 256 ? static_cast<std::uint8_t>(byte) : b[input + i];
        }
    }
    ret(c, b, length, 6);
}
void LCMapStringA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); map_string(c, b, false); }
void LCMapStringW(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); map_string(c, b, true); }
constexpr u32 guest_min_address = 0x10000;
constexpr u32 guest_max_address = 0x7ffeffff;
void GetSystemInfo(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto output = arg(c, b, 0);
    if (!output) throw std::runtime_error("GetSystemInfo: ponteiro nulo");
    constexpr u32 fields[] = {0, 4096, guest_min_address, guest_max_address,
                             1, 1, 586, 65536, 6};
    for (u32 i = 0; i < 9; ++i) cars_store32(b, output + i * 4, fields[i]);
    ret(c, b, 0, 1);
}
void GlobalMemoryStatus(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto output = arg(c, b, 0);
    if (!output) throw std::runtime_error("GlobalMemoryStatus: ponteiro nulo");
    struct sysinfo info {};
    if (sysinfo(&info) != 0) throw std::runtime_error("GlobalMemoryStatus: sysinfo falhou");
    const auto ram = std::uint64_t(info.totalram) * info.mem_unit;
    const auto available = std::min(ram, (std::uint64_t(info.freeram) + info.bufferram) * info.mem_unit);
    const auto limit32 = [](std::uint64_t bytes) { return static_cast<u32>(std::min(bytes, std::uint64_t{0x7fffffffu})); };
    constexpr u32 address_space = guest_max_address - guest_min_address + 1;
    const auto mapped = std::uint64_t(rt().image_size) + 0x204000u +
                        rt().heap_arena_end - rt().heap_arena_begin;
    const u32 fields[] = {
        32, static_cast<u32>(ram ? (ram - available) * 100 / ram : 0),
        limit32(ram), limit32(available),
        limit32(ram + std::uint64_t(info.totalswap) * info.mem_unit),
        limit32(available + std::uint64_t(info.freeswap) * info.mem_unit),
        address_space, mapped < address_space ? address_space - static_cast<u32>(mapped) : 0u};
    for (u32 i = 0; i < 8; ++i) cars_store32(b, output + i * 4, fields[i]);
    ret(c, b, 0, 1);
}
std::filesystem::path resolve_guest_path(std::string path, bool final_missing = false) {
    namespace fs = std::filesystem;
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.starts_with("//")) throw std::runtime_error("Caminho UNC ainda sem suporte");
    auto relative = rt().game_cwd;
    if (path.size() >= 2 && path[1] == ':') {
        if (path[0] != 'c' && path[0] != 'C') return {};
        path.erase(0, 2);
    }
    if (!path.empty() && path.front() == '/') {
        relative.clear();
        path.erase(0, path.find_first_not_of('/'));
    }
    const auto requested = (relative / path).lexically_normal();
    auto resolved = rt().game_root;
    for (auto component = requested.begin(); component != requested.end(); ++component) {
        if (component->empty() || *component == ".") continue;
        if (*component == ".." || component->string().find(':') != std::string::npos) return {};
        const auto candidate = resolved / *component;
        std::error_code error;
        if (fs::exists(candidate, error)) {
            resolved = fs::canonical(candidate, error);
        } else {
            const auto folded = lower(component->string());
            bool found = false;
            for (fs::directory_iterator it(resolved, error), end; !error && it != end; it.increment(error)) {
                if (lower(it->path().filename().string()) != folded) continue;
                resolved = fs::canonical(it->path(), error);
                found = true;
                break;
            }
            if (!found) {
                if (error || !final_missing || std::next(component) != requested.end()) return {};
                resolved = candidate;
            }
        }
        if (error) return {};
        const auto from_root = resolved.lexically_relative(rt().game_root);
        if (from_root.empty() || *from_root.begin() == "..") return {};
    }
    return resolved;
}
void GetCurrentDirectoryA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto capacity = arg(c, b, 0), output = arg(c, b, 1);
    auto path = rt().game_cwd.generic_string();
    std::replace(path.begin(), path.end(), '/', '\\');
    path = "C:\\" + path;
    if (capacity <= path.size()) return ret(c, b, static_cast<u32>(path.size() + 1), 2);
    if (!output) return fail(c, b, 87, 2);
    std::memcpy(b + output, path.c_str(), path.size() + 1);
    ret(c, b, static_cast<u32>(path.size()), 2);
}
void SetCurrentDirectoryA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto address = arg(c, b, 0);
    if (!address) return fail(c, b, 87, 1);
    const auto path = resolve_guest_path(cstr(b, address, 32767));
    std::error_code error;
    if (path.empty() || !std::filesystem::is_directory(path, error)) return fail(c, b, 3, 1);
    rt().game_cwd = path == rt().game_root ? std::filesystem::path{} : path.lexically_relative(rt().game_root);
    ret(c, b, 1, 1);
}
void GetFileAttributesA(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto address = arg(c, b, 0);
    const auto input = address ? cstr(b, address, 32767) : "";
    const auto path = input.empty() ? std::filesystem::path{} : resolve_guest_path(input);
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    if (path.empty() || error || !std::filesystem::exists(status)) {
        if (rt().trace) std::cerr << "[CARS] GetFileAttributesA: caminho não encontrado: " << input << '\n';
        cars_store32(b, cars_fs_base(c) + 0x34, 2);
        return ret(c, b, 0xffffffffu, 1);
    }
    const auto readonly = (status.permissions() & std::filesystem::perms::owner_write) == std::filesystem::perms::none;
    const u32 attributes = std::filesystem::is_directory(status) ? 0x10 : 0x20;
    ret(c, b, attributes | readonly, 1);
}

bool valid_buffer(u32 a,std::size_t n){return n==0||(a&&rt().mapped&&rt().mapped(a,n));}
void file_fail(X86Context& c,std::uint8_t* b,u32 error,unsigned nargs,u32 value=0){
    cars_store32(b,cars_fs_base(c)+0x34,error);ret(c,b,value,nargs);
}
u32 file_error(int e){switch(e){case ENOENT:return 2;case ENOTDIR:return 3;case EACCES:case EPERM:case ELOOP:return 5;case EEXIST:return 80;case ENOSPC:return 112;case EBADF:return 6;default:return 87;}}
std::string file_name(std::uint8_t* b,u32 a,bool wide){
    std::string result;
    for(unsigned i=0;i<32767;++i){
        const unsigned stride=wide?2:1;
        if(!valid_buffer(a+i*stride,stride))throw std::runtime_error("nome de arquivo fora da memoria convidada");
        auto ch=cars_load_n(b,a+i*stride,stride);if(!ch)return result;
        if(!wide)ch=ansi_to_utf16(static_cast<std::uint8_t>(ch));
        if(ch>=0xd800&&ch<=0xdfff)throw std::runtime_error("nome UTF16 surrogate ainda nao suportado");
        if(ch<128)result+=char(ch);
        else if(ch<2048){result+=char(0xc0|(ch>>6));result+=char(0x80|(ch&63));}
        else{result+=char(0xe0|(ch>>12));result+=char(0x80|((ch>>6)&63));result+=char(0x80|(ch&63));}
    }throw std::runtime_error("nome de arquivo sem terminador");
}
// Lexical guest path only: does not require the target to exist or expose host paths.
void GetFullPathNameA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto input=arg(c,b,0),capacity=arg(c,b,1),output=arg(c,b,2),part=arg(c,b,3);
    if(!valid_buffer(input,1)||(part&&!valid_buffer(part,4)))return file_fail(c,b,87,4);
    std::string name;
    for(u32 i=0;i<32767;++i){
        if(!valid_buffer(input+i,1))return file_fail(c,b,87,4);
        const char ch=char(b[input+i]);if(!ch)break;
        name+=ch;if(i==32766)return file_fail(c,b,206,4);
    }
    if(name.empty())return file_fail(c,b,123,4);
    std::replace(name.begin(),name.end(),'\\','/');
    if(name.starts_with("//"))return file_fail(c,b,123,4);
    if(name.size()>=2&&name[1]==':'){
        if(name[0]!='C'&&name[0]!='c')return file_fail(c,b,15,4);
        name.erase(0,2);
    }
    if(name.find(':')!=std::string::npos)return file_fail(c,b,123,4);
    std::vector<std::string> components;
    if(!name.starts_with('/'))for(const auto& p:rt().game_cwd)if(p!="."&&!p.empty())components.push_back(p.string());
    for(const auto& p:std::filesystem::path(name)){
        const auto v=p.string();if(v.empty()||v=="/"||v==".")continue;
        if(v==".."){if(!components.empty())components.pop_back();}
        else components.push_back(v);
    }
    std::string full="C:\\";
    for(const auto& v:components){if(full.back()!='\\')full+='\\';full+=v;}
    const bool directory=components.empty()||name.ends_with('/');
    if(directory&&full.back()!='\\')full+='\\';
    const auto needed=static_cast<u32>(full.size()+1);
    if(capacity<needed)return ret(c,b,needed,4);
    if(!valid_buffer(output,needed))return file_fail(c,b,87,4);
    std::memcpy(b+output,full.c_str(),needed);
    if(part)cars_store32(b,part,directory?0:output+static_cast<u32>(full.find_last_of('\\')+1));
    if(rt().trace)std::cerr<<"[FILE] GetFullPathName "<<full<<"\n";
    ret(c,b,needed-1,4);
}

// FILETIME is an unsigned count of 100 ns intervals since 1601-01-01 UTC.
// Convert using the host's timezone rules for the supplied timestamp, not now.
constexpr std::uint64_t filetime_second=10000000ull, filetime_epoch=11644473600ull;
bool decode_filetime(std::uint8_t* b,u32 address,std::uint64_t& ticks,std::time_t& seconds){
    if(!valid_buffer(address,8))return false;
    ticks=(std::uint64_t(cars_load32(b,address+4))<<32)|cars_load32(b,address);
    if(ticks>=0x8000000000000000ull)return false;
    const auto unix_sec=static_cast<std::int64_t>(ticks/filetime_second)-static_cast<std::int64_t>(filetime_epoch);
    if(unix_sec<std::numeric_limits<std::time_t>::min()||unix_sec>std::numeric_limits<std::time_t>::max())return false;
    seconds=static_cast<std::time_t>(unix_sec);return true;
}
void FileTimeToLocalFileTime(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto in=arg(c,b,0),out=arg(c,b,1);
    std::uint64_t ticks;std::time_t seconds;
    if(!valid_buffer(out,8)||!decode_filetime(b,in,ticks,seconds))return file_fail(c,b,87,2);
    std::tm local{};
    if(!localtime_r(&seconds,&local))return file_fail(c,b,87,2);
    const auto offset=static_cast<std::int64_t>(local.tm_gmtoff)*static_cast<std::int64_t>(filetime_second);
    if(offset<0&&ticks<static_cast<std::uint64_t>(-offset))return file_fail(c,b,87,2);
    const auto converted=offset<0?ticks-static_cast<std::uint64_t>(-offset):ticks+static_cast<std::uint64_t>(offset);
    if(converted>=0x8000000000000000ull)return file_fail(c,b,87,2);
    store_u64(b,out,converted);ret(c,b,1,2);
}
void FileTimeToSystemTime(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto in=arg(c,b,0),out=arg(c,b,1);
    std::uint64_t ticks;std::time_t seconds;std::tm utc{};
    if(!valid_buffer(out,16)||!decode_filetime(b,in,ticks,seconds)||!gmtime_r(&seconds,&utc))return file_fail(c,b,87,2);
    const auto year=utc.tm_year+1900;
    if(year<1601||year>30827)return file_fail(c,b,87,2);
    const u32 fields[]={u32(year),u32(utc.tm_mon+1),u32(utc.tm_wday),u32(utc.tm_mday),u32(utc.tm_hour),u32(utc.tm_min),u32(utc.tm_sec),u32((ticks%filetime_second)/10000)};
    for(unsigned i=0;i<8;++i)cars_store_n(b,out+i*2,fields[i],2);
    ret(c,b,1,2);
}

// TIME_ZONE_INFORMATION: fixed 172-byte Win32 structure. Derive recurring
// transition rules from the host timezone in the current year when available.
void GetTimeZoneInformation(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const u32 out=arg(c,b,0);
    if(!valid_buffer(out,172))return file_fail(c,b,87,1,0xffffffffu);
    const std::time_t now=std::time(nullptr);
    std::tm current{};if(!localtime_r(&now,&current))return file_fail(c,b,87,1,0xffffffffu);
    struct Rule {bool present=false;std::tm local{};long offset=0;std::string name;};
    Rule standard,summer;
    auto sample=[&](const std::tm& t){auto& r=t.tm_isdst>0?summer:standard;r.present=true;r.local=t;r.offset=t.tm_gmtoff;r.name=t.tm_zone?t.tm_zone:"";};
    sample(current);
    struct Transition {bool found=false;std::tm before{};};
    Transition to_standard,to_summer;
    std::tm jan{};jan.tm_year=current.tm_year;jan.tm_mon=0;jan.tm_mday=1;jan.tm_isdst=-1;
    auto start=mktime(&jan);
    if(start!=std::time_t(-1)){
        std::tm previous{};localtime_r(&start,&previous);
        auto prev=start;
        for(int d=1;d<=370;++d){
            auto instant=start+std::time_t(d)*86400;
            std::tm t{};if(!localtime_r(&instant,&t))break;
            if(t.tm_year!=current.tm_year)break;
            sample(t);
            if((previous.tm_isdst>0)!=(t.tm_isdst>0)){
                auto lo=prev,hi=instant;
                while(hi-lo>1){auto mid=lo+(hi-lo)/2;std::tm m{};localtime_r(&mid,&m);if((m.tm_isdst>0)==(previous.tm_isdst>0))lo=mid;else hi=mid;}
                // Windows transition time is local wall clock immediately before the offset change.
                auto wall=hi+previous.tm_gmtoff;auto& tr=t.tm_isdst>0?to_summer:to_standard;
                if(gmtime_r(&wall,&tr.before))tr.found=true;
            }
            previous=t;prev=instant;
        }
    }
    std::memset(b+out,0,172);
    auto name=[&](u32 p,const std::string& n){for(unsigned i=0;i<std::min<std::size_t>(31,n.size());++i)cars_store_n(b,p+2*i,static_cast<unsigned char>(n[i]),2);};
    auto date=[&](u32 p,const Transition& tr){const auto& t=tr.before;const unsigned f[]={unsigned(t.tm_year+1900),unsigned(t.tm_mon+1),unsigned(t.tm_wday),unsigned(t.tm_mday),unsigned(t.tm_hour),unsigned(t.tm_min),unsigned(t.tm_sec),0};for(unsigned i=0;i<8;++i)cars_store_n(b,p+2*i,f[i],2);};
    const bool seasonal=standard.present&&summer.present&&to_standard.found&&to_summer.found;
    const auto bias=-static_cast<std::int32_t>((seasonal?standard.offset:current.tm_gmtoff)/60);
    cars_store32(b,out,u32(bias));name(out+4,seasonal?standard.name:(current.tm_zone?current.tm_zone:""));
    if(seasonal){
        date(out+68,to_standard);name(out+88,summer.name);date(out+152,to_summer);
        cars_store32(b,out+168,u32(-static_cast<std::int32_t>((summer.offset-standard.offset)/60)));
    }
    const u32 result=seasonal?(current.tm_isdst>0?2u:1u):0u;
    if(rt().trace)std::cerr<<"[TIMEZONE] bias="<<bias<<" min result="<<result<<"\n";
    ret(c,b,result,1);
}

bool file_match(std::string pattern,std::string name){
    pattern=lower(pattern);name=lower(name);if(pattern=="*.*")pattern="*";
    std::size_t p=0,n=0,star=std::string::npos,retry=0;
    while(n<name.size()){
        if(p<pattern.size()&&(pattern[p]=='?'||pattern[p]==name[n])){++p;++n;}
        else if(p<pattern.size()&&pattern[p]=='*'){star=p++;retry=n;}
        else if(star!=std::string::npos){p=star+1;n=++retry;}
        else return false;
    }while(p<pattern.size()&&pattern[p]=='*')++p;return p==pattern.size();
}
bool find_data(std::uint8_t* b,u32 out,const std::filesystem::path& path){
    struct stat st{};if(lstat(path.c_str(),&st)!=0||S_ISLNK(st.st_mode))return false;
    const auto name=path.filename().string();if(name.size()>=260)return false;
    std::memset(b+out,0,320);
    cars_store32(b,out,(S_ISDIR(st.st_mode)?16u:32u)|((st.st_mode&S_IWUSR)?0u:1u));
    auto time=[](std::int64_t sec){return std::uint64_t((sec+11644473600ll)*10000000ll);};
    store_u64(b,out+4,time(st.st_ctime));store_u64(b,out+12,time(st.st_atime));store_u64(b,out+20,time(st.st_mtime));
    const auto size=S_ISREG(st.st_mode)?std::uint64_t(st.st_size):0;
    cars_store32(b,out+28,u32(size>>32));cars_store32(b,out+32,u32(size));
    std::memcpy(b+out+44,name.c_str(),name.size()+1);return true;
}
void FindFirstFileA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto a=arg(c,b,0),out=arg(c,b,1);
    if(!valid_buffer(a,1)||!valid_buffer(out,320))return file_fail(c,b,87,2,0xffffffffu);
    auto pattern=file_name(b,a,false);if(rt().trace)std::cerr<<"[FILE] FindFirstFile "<<pattern<<"\n";std::replace(pattern.begin(),pattern.end(),'\\','/');
    auto slash=pattern.find_last_of('/');std::string dir=slash==std::string::npos?".":pattern.substr(0,slash+1);
    auto leaf=slash==std::string::npos?pattern:pattern.substr(slash+1);
    if(slash==std::string::npos&&leaf.size()>1&&leaf[1]==':'){dir=leaf.substr(0,2);leaf.erase(0,2);}
    const auto root=resolve_guest_path(dir);std::error_code ec;
    if(root.empty()||!std::filesystem::is_directory(root,ec)){if(rt().trace)std::cerr<<"[FILE] FindFirstFile parent not found: "<<dir<<" (error 3)\n";return file_fail(c,b,3,2,0xffffffffu);}
    Runtime::FindCursor cursor;
    for(std::filesystem::directory_iterator it(root,ec),end;!ec&&it!=end;it.increment(ec)){
        if(file_match(leaf,it->path().filename().string())&&!it->is_symlink(ec))cursor.paths.push_back(it->path());
    }
    if(ec){if(rt().trace)std::cerr<<"[FILE] FindFirstFile enumeration failed: "<<ec.message()<<"\n";return file_fail(c,b,5,2,0xffffffffu);}
    std::sort(cursor.paths.begin(),cursor.paths.end());
    while(cursor.next<cursor.paths.size()){
        if(find_data(b,out,cursor.paths[cursor.next++])){
            const auto handle=rt().next_file_handle++;if(rt().trace)std::cerr<<"[FILE] FindFirstFile found: "<<cursor.paths[cursor.next-1].filename().string()<<"\n";rt().find_handles.emplace(handle,std::move(cursor));return ret(c,b,handle,2);
        }
    }if(rt().trace)std::cerr<<"[FILE] FindFirstFile no match: "<<pattern<<" (error 2)\n";return file_fail(c,b,2,2,0xffffffffu);
}
void FindNextFileA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto it=rt().find_handles.find(arg(c,b,0));const auto out=arg(c,b,1);
    if(it==rt().find_handles.end())return file_fail(c,b,6,2);
    if(!valid_buffer(out,320))return file_fail(c,b,87,2);
    auto& f=it->second;while(f.next<f.paths.size())if(find_data(b,out,f.paths[f.next++]))return ret(c,b,1,2);
    return file_fail(c,b,18,2);
}
void FindClose(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);if(!rt().find_handles.erase(arg(c,b,0)))return file_fail(c,b,6,1);ret(c,b,1,1);}
int guest_fd(u32 handle){
    if(handle>=Runtime::std_handle_base&&handle<Runtime::std_handle_base+3)return int(handle-Runtime::std_handle_base);
    auto it=rt().file_handles.find(handle);return it==rt().file_handles.end()?-1:*it->second;
}
void create_file(X86Context& c,std::uint8_t* b,bool wide){
    const auto a=arg(c,b,0),access=arg(c,b,1),creation=arg(c,b,4),attrs=arg(c,b,5);
    if(!valid_buffer(a,wide?2:1)||creation<1||creation>5)return file_fail(c,b,87,7,0xffffffffu);
    if(access&~0xc0000000u)return file_fail(c,b,87,7,0xffffffffu);
    const bool write=access&0x40000000u,read=access&0x80000000u;
    if((creation==2||creation==5)&&!write)return file_fail(c,b,5,7,0xffffffffu);
    const auto requested=file_name(b,a,wide);
    const bool archive=read&&!write&&creation==3&&!(attrs&0x40000000u)&&
        requested.size()>=4&&lower(requested.substr(requested.size()-4))==".pak";
    const auto key=std::make_pair(rt().game_cwd,requested);
    if(archive){
        if(auto found=rt().archives.find(key);found!=rt().archives.end()){
            const auto handle=rt().next_file_handle++;
            rt().file_handles.emplace(handle,found->second);
            rt().archive_positions.emplace(handle,std::make_shared<std::int64_t>(0));
            if(rt().window)rt().window->archive_opened(true);
            return ret(c,b,handle,7);
        }
    }else if(write||creation!=3){
        rt().archives.clear();
#ifdef __ANDROID__
        rt().archive_streams.clear();
#endif
    }
    // Resolve the parent for OPEN_EXISTING too, so a missing leaf yields ERROR_FILE_NOT_FOUND.
    const auto path=resolve_guest_path(requested,true);
    if(rt().trace)std::cerr<<"[FILE] CreateFile "<<requested<<" access=0x"<<std::hex<<access<<std::dec<<" creation="<<creation<<"\n";
    if(path.empty()){if(rt().trace)std::cerr<<"[FILE] parent missing or invalid\n";return file_fail(c,b,3,7,0xffffffffu);}
    // A missing file is not synthesized; open() must return the real filesystem error.
    int flags=write?(read?O_RDWR:O_WRONLY):O_RDONLY;
    if(creation==1)flags|=O_CREAT|O_EXCL;else if(creation==2)flags|=O_CREAT|O_TRUNC;else if(creation==4)flags|=O_CREAT;else if(creation==5)flags|=O_TRUNC;
    struct stat before{};const bool existed=stat(path.c_str(),&before)==0;
    if(existed&&!S_ISREG(before.st_mode))return file_fail(c,b,5,7,0xffffffffu);
    const auto fd=open(path.c_str(),flags|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0666);
    if(fd<0){const int e=errno;if(rt().trace)std::cerr<<"[FILE] open failed error="<<file_error(e)<<"\n";return file_fail(c,b,file_error(e),7,0xffffffffu);}
    struct stat after{};if(fstat(fd,&after)!=0||!S_ISREG(after.st_mode)){close(fd);return file_fail(c,b,5,7,0xffffffffu);}
    const auto handle=rt().next_file_handle++;
    rt().file_handles.emplace(handle,std::shared_ptr<int>(new int(fd),[](int* f){close(*f);delete f;}));
    if(archive && rt().archives.size()<16){
        rt().archives.emplace(key,rt().file_handles.at(handle));
#ifdef __ANDROID__
        rt().archive_streams.emplace(fd,Runtime::ArchiveStream{after.st_size});
        // A small prefix for the first directory reads. The kernel owns and
        // invalidates cached data. No guest-visible file position changes.
        if(after.st_size>0)
            (void)posix_fadvise(fd,0,std::min<off_t>(65536,after.st_size),POSIX_FADV_WILLNEED);
#endif
        rt().archive_positions.emplace(handle,std::make_shared<std::int64_t>(0));
        if(rt().window)rt().window->archive_opened(false);
    }
    if(attrs&0x40000000u)rt().overlapped_handles.insert(handle);
    if(creation==2||creation==4)cars_store32(b,cars_fs_base(c)+0x34,existed?183:0);
    ret(c,b,handle,7);
}
void CreateFileA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);create_file(c,b,false);}
void CreateFileW(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);create_file(c,b,true);}
void CloseHandle(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto h=arg(c,b,0);
    if(rt().file_handles.erase(h)){rt().archive_positions.erase(h);rt().overlapped_handles.erase(h);return ret(c,b,1,1);}
    if(rt().mapping_handles.erase(h))return ret(c,b,1,1);
    std::lock_guard lock(rt().sync_mutex);
    if(rt().sync_handles.erase(h))return ret(c,b,1,1);
    return file_fail(c,b,6,1);
}
void file_io(X86Context& c,std::uint8_t* b,bool writing){
    const auto fd=guest_fd(arg(c,b,0));const auto data=arg(c,b,1),n=arg(c,b,2),done=arg(c,b,3),overlap=arg(c,b,4);
    if(!valid_buffer(done,4))return file_fail(c,b,87,5);
    cars_store32(b,done,0);
    if(fd<0)return file_fail(c,b,6,5);
    if(overlap||rt().overlapped_handles.contains(arg(c,b,0))||!valid_buffer(data,n)||n>0x7fffffffu)return file_fail(c,b,87,5);
    ssize_t count;
    const auto cursor=rt().archive_positions.find(arg(c,b,0));
    if(cursor!=rt().archive_positions.end()){
        if(writing)return file_fail(c,b,5,5);
        auto& pos=*cursor->second;
        if(pos>std::numeric_limits<std::int64_t>::max()-n)return file_fail(c,b,87,5);
        do{count=pread(fd,b+data,n,pos);}while(count<0&&errno==EINTR);
        if(count>0){
#ifdef __ANDROID__
            // Only prefetch after consecutive reads on the same archive.
            // Random seeks still use pread directly, even on shared descriptors.
            auto& streams=rt().archive_streams;
            if(auto it=streams.find(fd);it!=streams.end()&&it->second.enabled){
                auto& stream=it->second;
                const auto next=pos+count;
                if(pos==stream.next&&next<stream.size&&
                   (next<stream.start||next>=stream.end)){
                    stream.start=next;
                    const auto length=std::min<std::int64_t>(262144,stream.size-next);
                    stream.end=next+length;
                    stream.enabled=posix_fadvise(fd,next,length,POSIX_FADV_WILLNEED)==0;
                }
                stream.next=next;
            }
#endif
            pos+=count;
        }
    }else{
        do{count=writing?write(fd,b+data,n):read(fd,b+data,n);}while(count<0&&errno==EINTR);
    }
    if(count<0)return file_fail(c,b,file_error(errno),5);
    if(!writing&&count>0&&rt().window)rt().window->file_read(u32(count));
    cars_store32(b,done,u32(count));ret(c,b,1,5);
}
void ReadFile(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);file_io(c,b,false);}
void WriteFile(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);file_io(c,b,true);}
void GetFileSize(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto fd=guest_fd(arg(c,b,0));const auto hi=arg(c,b,1);struct stat st{};
    if(hi&&!valid_buffer(hi,4))return file_fail(c,b,87,2,0xffffffffu);
    if(fd<0||fstat(fd,&st)!=0)return file_fail(c,b,6,2,0xffffffffu);
    const auto n=std::uint64_t(st.st_size);if(hi)cars_store32(b,hi,u32(n>>32));
    else if(n>0xffffffffu)return file_fail(c,b,87,2,0xffffffffu);
    cars_store32(b,cars_fs_base(c)+0x34,0);ret(c,b,u32(n),2);
}
void SetFilePointer(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const int fd=guest_fd(arg(c,b,0));const auto lo=arg(c,b,1),hi=arg(c,b,2),mode=arg(c,b,3);
    if(fd<0)return file_fail(c,b,6,4,0xffffffffu);
    if(mode>2||(hi&&!valid_buffer(hi,4)))return file_fail(c,b,87,4,0xffffffffu);
    const auto offset=hi?std::bit_cast<std::int64_t>((std::uint64_t(cars_load32(b,hi))<<32)|lo):std::int64_t(std::bit_cast<std::int32_t>(lo));
    std::int64_t result;
    if(auto cursor=rt().archive_positions.find(arg(c,b,0));cursor!=rt().archive_positions.end()){
        std::int64_t base=mode==1?*cursor->second:0;
        if(mode==2){
            struct stat st{};
            if(fstat(fd,&st))return file_fail(c,b,file_error(errno),4,0xffffffffu);
            base=st.st_size;
        }
        if(offset < -base)return file_fail(c,b,131,4,0xffffffffu);
        if(offset > std::numeric_limits<std::int64_t>::max()-base)return file_fail(c,b,87,4,0xffffffffu);
        result=base+offset;
        *cursor->second=result;
    }else result=lseek(fd,offset,mode==0?SEEK_SET:mode==1?SEEK_CUR:SEEK_END);
    if(result<0)return file_fail(c,b,errno==EINVAL?131:file_error(errno),4,0xffffffffu);
    if(hi)cars_store32(b,hi,u32(std::uint64_t(result)>>32));
    cars_store32(b,cars_fs_base(c)+0x34,0);ret(c,b,u32(result),4);
}
void FlushFileBuffers(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    int fd=guest_fd(arg(c,b,0));if(fd<0)return file_fail(c,b,6,1);if(fsync(fd))return file_fail(c,b,file_error(errno),1);ret(c,b,1,1);
}
void SetEndOfFile(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    int fd=guest_fd(arg(c,b,0));if(fd<0)return file_fail(c,b,6,1);auto pos=lseek(fd,0,SEEK_CUR);
    if(pos<0||ftruncate(fd,pos))return file_fail(c,b,file_error(errno),1);
    ret(c,b,1,1);
}

// Private, process-local registry. No host registry, fabricated installation
// keys, or license values. Missing keys/values return ERROR_FILE_NOT_FOUND.
std::optional<std::string> registry_path(u32 key){
    if(key==0x80000000u)return "hkcr";
    if(key==0x80000001u)return "hkcu";
    if(key==0x80000002u)return "hklm";
    if(key==0x80000003u)return "hku";
    if(key==0x80000005u)return "hkcc";
    const auto it=rt().registry_handles.find(key);
    if(it==rt().registry_handles.end())return {};
    return it->second.path;
}
bool registry_string(std::uint8_t* b,u32 p,std::string& s){
    s.clear();if(!p)return true;
    for(unsigned i=0;i<32767;++i){
        if(!valid_buffer(p+i,1))return false;
        const char ch=char(b[p+i]);if(!ch)return true;s+=ch;
    }return false;
}
void registry_open(X86Context& c,std::uint8_t* b,unsigned argc,bool create){
    const auto parent=arg(c,b,0),name=arg(c,b,1),out=arg(c,b,argc-1);
    auto path=registry_path(parent);std::string sub;
    if(!path)return ret(c,b,6,argc);
    if(!valid_buffer(out,4)||!registry_string(b,name,sub))return ret(c,b,87,argc);
    if(argc==5&&arg(c,b,2)!=0)return ret(c,b,87,argc);
    const auto access=argc==5?arg(c,b,3):0x2001fu;
    if(!sub.empty())*path+="\\"+lower(sub);
    if(rt().trace)std::cerr<<"[REG] "<<(create?"create ":"open ")<<*path<<"\n";
    if(!sub.empty()&&!rt().registry_keys.contains(*path)){
        if(!create){cars_store32(b,out,0);return ret(c,b,2,argc);}
        std::size_t pos=path->find('\\');
        while(pos!=std::string::npos){pos=path->find('\\',pos+1);rt().registry_keys.try_emplace(path->substr(0,pos));}
    }
    const u32 handle=rt().next_registry_handle++;
    rt().registry_handles.emplace(handle,Runtime::RegistryHandle{*path,access});
    cars_store32(b,out,handle);ret(c,b,0,argc);
}
void RegOpenKeyA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);registry_open(c,b,3,false);}
void RegOpenKeyExA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);registry_open(c,b,5,false);}
void RegCreateKeyA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);registry_open(c,b,3,true);}
void RegCloseKey(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto key=arg(c,b,0);
    if(!registry_path(key))return ret(c,b,6,1);
    rt().registry_handles.erase(key);ret(c,b,0,1);
}
bool registry_access(u32 key,u32 required){
    const auto it=rt().registry_handles.find(key);
    return it==rt().registry_handles.end()||(it->second.access&required)==required;
}
void RegSetValueExA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto key=arg(c,b,0),type=arg(c,b,3),data=arg(c,b,4),size=arg(c,b,5);
    const auto path=registry_path(key);std::string name;
    if(!path)return ret(c,b,6,6);
    if(!registry_access(key,2))return ret(c,b,5,6);
    if(arg(c,b,2)||!registry_string(b,arg(c,b,1),name)||size>4*1024*1024||!valid_buffer(data,size))return ret(c,b,87,6);
    Runtime::RegistryValue value{type,{}};
    if(size)value.data.assign(b+data,b+data+size);
    rt().registry_keys[*path][lower(name)]=std::move(value);
    if(rt().trace)std::cerr<<"[REG] set "<<*path<<" / "<<name<<" ("<<size<<" bytes)\n";
    ret(c,b,0,6);
}
void RegQueryValueExA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto key=arg(c,b,0),type=arg(c,b,3),data=arg(c,b,4),size=arg(c,b,5);
    const auto path=registry_path(key);std::string name;
    if(!path)return ret(c,b,6,6);
    if(!registry_access(key,1))return ret(c,b,5,6);
    if(arg(c,b,2)||!registry_string(b,arg(c,b,1),name)||(type&&!valid_buffer(type,4))||(size&&!valid_buffer(size,4))||(data&&!size))return ret(c,b,87,6);
    if(rt().trace)std::cerr<<"[REG] query "<<*path<<" / "<<name<<"\n";
    const auto k=rt().registry_keys.find(*path);
    if(k==rt().registry_keys.end())return ret(c,b,2,6);
    const auto v=k->second.find(lower(name));if(v==k->second.end())return ret(c,b,2,6);
    const u32 length=static_cast<u32>(v->second.data.size());
    const auto capacity=size?cars_load32(b,size):0;
    if(type)cars_store32(b,type,v->second.type);
    if(size)cars_store32(b,size,length);
    if(data&&capacity<length)return ret(c,b,234,6);
    if(data&&!valid_buffer(data,length))return ret(c,b,87,6);
    if(data&&length)std::memcpy(b+data,v->second.data.data(),length);
    ret(c,b,0,6);
}

// Win32 synchronization objects, scoped to the guest process.
// Guest thread scheduling is not implemented yet; waits never pretend to succeed.
u32 sync_tid(X86Context& c,std::uint8_t* b){return cars_load32(b,cars_fs_base(c)+0x24);}
void sync_create(X86Context& c,std::uint8_t* b,bool event){
    const unsigned argc=event?4:3;
    const auto namep=arg(c,b,argc-1);
    std::string name;
    if(!registry_string(b,namep,name))return file_fail(c,b,87,argc);
    std::lock_guard lock(rt().sync_mutex);
    std::shared_ptr<Runtime::SyncObject> obj;
    if(!name.empty()){
        auto it=rt().sync_names.find(name);
        if(it!=rt().sync_names.end())obj=it->second.lock();
    }
    const bool existed=bool(obj);
    if(obj&&obj->event!=event)return file_fail(c,b,6,argc);
    if(!obj){
        obj=std::make_shared<Runtime::SyncObject>();
        obj->event=event;
        if(event){obj->manual=arg(c,b,1)!=0;obj->signaled=arg(c,b,2)!=0;}
        else if(arg(c,b,1)){obj->owner=sync_tid(c,b);obj->depth=1;}
        if(!name.empty())rt().sync_names[name]=obj;
    }
    const auto handle=rt().next_sync_handle++;
    rt().sync_handles.emplace(handle,obj);
    if(rt().trace)std::cerr<<"[SYNC] "<<(event?"event":"mutex")<<" handle=0x"<<std::hex<<handle<<std::dec<<" existing="<<existed<<"\n";
    cars_store32(b,cars_fs_base(c)+0x34,existed?183:0);
    ret(c,b,handle,argc);
}
void CreateMutexA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);sync_create(c,b,false);}
void CreateEventA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);sync_create(c,b,true);}
void ReleaseMutex(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    std::lock_guard lock(rt().sync_mutex);
    const auto it=rt().sync_handles.find(arg(c,b,0));
    if(it==rt().sync_handles.end()||it->second->event)return file_fail(c,b,6,1);
    auto& o=*it->second;
    if(!o.depth||o.owner!=sync_tid(c,b))return file_fail(c,b,288,1);
    if(!--o.depth)o.owner=0;
    rt().sync_cv.notify_all();ret(c,b,1,1);
}
void event_state(X86Context& c,std::uint8_t* b,bool signaled){
    std::lock_guard lock(rt().sync_mutex);
    const auto it=rt().sync_handles.find(arg(c,b,0));
    if(it==rt().sync_handles.end()||!it->second->event||it->second->thread)return file_fail(c,b,6,1);
    if(!signaled)it->second->audio_edge_us.store(0);
    it->second->signaled=signaled;if(signaled)rt().sync_cv.notify_all();ret(c,b,1,1);
}
void SetEvent(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);event_state(c,b,true);}
void ResetEvent(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);event_state(c,b,false);}
void wait_objects(X86Context& c,std::uint8_t* b,bool multiple){
    // Even a permanently signaled manual-reset event must not monopolize the baton.
    if(rt().checkpoint_thread)rt().checkpoint_thread(c);
    const unsigned argc=multiple?4:2;
    const auto count=multiple?arg(c,b,0):1u, array=multiple?arg(c,b,1):0u;
    const auto timeout=arg(c,b,argc-1);
    const bool all=multiple&&arg(c,b,2)!=0;
    if(!count||count>64||(multiple&&!valid_buffer(array,count*4)))return file_fail(c,b,87,argc,0xffffffffu);
    const auto tid=sync_tid(c,b);
    std::unique_lock lock(rt().sync_mutex);
    std::vector<std::shared_ptr<Runtime::SyncObject>> objects;
    std::vector<u32> handles;
    const auto began=std::chrono::steady_clock::now();
    const auto seq=rt().trace?++rt().wait_trace_counts[tid]:0;
    for(u32 i=0;i<count;++i){
        const auto h=multiple?cars_load32(b,array+i*4):arg(c,b,0);
        auto it=rt().sync_handles.find(h);
        if(it==rt().sync_handles.end())return file_fail(c,b,6,argc,0xffffffffu);
        if(all&&std::find(objects.begin(),objects.end(),it->second)!=objects.end())return file_fail(c,b,87,argc,0xffffffffu);
        objects.push_back(it->second);handles.push_back(h);
    }
    auto ready=[&](const auto& o){return o->event?o->signaled.load():!o->depth||o->owner==tid;};
    auto available=[&]{return all?std::all_of(objects.begin(),objects.end(),ready):std::any_of(objects.begin(),objects.end(),ready);};
    const bool initially_ready=available();
    std::int64_t audio_delay_us=-1;
    auto finish=[&](u32 result){
        if(rt().trace){
            const auto elapsed=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-began).count();
            if(seq<=8||seq%256==0||elapsed>=100000){
                std::cerr<<"[GUEST-WAIT] tid="<<tid<<" count="<<count<<" all="<<all<<" timeout="<<timeout
                         <<" initially_ready="<<initially_ready<<" handles=";
                for(size_t i=0;i<objects.size();++i){
                    const auto& o=*objects[i];
                    if(i)std::cerr<<',';
                    std::cerr<<"0x"<<std::hex<<handles[i]<<std::dec<<':'<<(o.thread?"thread":o.event?(o.manual?"manual-event":"auto-event"):"mutex")
                             <<":signaled="<<o.signaled<<":owner="<<o.owner<<":depth="<<o.depth;
                }
                if(audio_delay_us>=0)std::cerr<<" audio_ready_ms="<<audio_delay_us/1000.0;
                std::cerr<<" result="<<result<<" blocked_ms="<<elapsed/1000.0<<" seq="<<seq<<"\n";
            }
        }
        ret(c,b,result,argc);
    };
    if(!initially_ready){
        if(!timeout)return finish(258);
        if(rt().aot_cooperative){
            using Clock=std::chrono::steady_clock;
            const auto deadline=timeout==0xffffffffu?Clock::time_point::max():Clock::now()+std::chrono::milliseconds(timeout);
            while(!available()){
                if(Clock::now()>=deadline)return finish(258);
                if(!rt().block_thread)throw std::runtime_error("Blocking wait scheduler unavailable");
                lock.unlock();
                rt().block_thread(c,deadline,[&]{std::lock_guard guard(rt().sync_mutex);return available();});
                lock.lock();
            }
        }else if(rt().defer_wait){
            if(rt().defer_wait(c,timeout))return finish(258);
            return; // retry this HLE entry when the scheduler resumes the thread
        }else{
            if(timeout==0xffffffffu)throw std::runtime_error("Infinite wait on unsignaled object: guest thread scheduler required");
            if(!rt().sync_cv.wait_for(lock,std::chrono::milliseconds(timeout),available))return finish(258);
        }
    }
    auto acquire=[&](auto& o){
        if(!o->event){o->owner=tid;++o->depth;return;}
        const auto edge=o->manual?o->audio_edge_us.load():o->audio_edge_us.exchange(0);
        if(!o->manual)o->signaled=false;
        if(rt().trace&&edge){
            const auto now=std::chrono::steady_clock::now().time_since_epoch();
            const auto elapsed=std::chrono::duration_cast<std::chrono::microseconds>(now).count()-edge;
            if(elapsed>audio_delay_us)audio_delay_us=elapsed;
        }
    };
    if(all){for(auto& o:objects)acquire(o);return finish(0);}
    for(u32 i=0;i<count;++i)if(ready(objects[i])){acquire(objects[i]);return finish(i);}
    return file_fail(c,b,6,argc,0xffffffffu);
}
// Guest threads share memory and each receives a stack, TEB and TLS.
void CreateThread(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto entry=arg(c,b,2),param=arg(c,b,3),flags=arg(c,b,4),out=arg(c,b,5);
    if(!rt().spawn_thread)return file_fail(c,b,120,6);
    if((out&&!valid_buffer(out,4))||(flags&~0x10004u))return file_fail(c,b,87,6);
    bool executable=false;
    for(const auto& sec:rt().code_regions)if(entry>=sec.first&&entry<sec.end){executable=true;break;}
    if(!executable)return file_fail(c,b,87,6);
    const auto requested=arg(c,b,1);
    if(requested>4*1024*1024)return file_fail(c,b,8,6);
    const u32 stack=std::max(1024u*1024u,(requested+4095u)&~4095u);
    const u32 bytes=stack+8192;
    const auto capacity=heap_capacity(bytes);
    auto block=heap_has_room(Runtime::process_heap,capacity)?find_heap_gap(capacity):0;
    if(!block||!valid_buffer(block,bytes))return file_fail(c,b,8,6);
    heap_insert_block(block,Runtime::HeapBlock{Runtime::process_heap,capacity,bytes});
    const u32 teb=(block+4095)&~4095u,limit=teb+4096,top=limit+stack;
    std::memset(b+teb,0,4096);
    auto obj=std::make_shared<Runtime::SyncObject>();obj->thread=true;obj->event=true;obj->manual=true;obj->tid=rt().next_tid;rt().next_tid+=4;obj->suspend=(flags&4)?1:0;
    cars_store32(b,teb,0xffffffffu);cars_store32(b,teb+4,top);cars_store32(b,teb+8,limit);
    cars_store32(b,teb+0x18,teb);cars_store32(b,teb+0x20,cars_load32(b,cars_fs_base(c)+0x20));
    cars_store32(b,teb+0x24,obj->tid);cars_store32(b,teb+0x30,cars_load32(b,cars_fs_base(c)+0x30));
    rt().tls_tebs.insert(teb);
    if(!rt().release_thread_stack){
        rt().release_thread_stack=[](u32 address){
            const auto it=rt().heap_blocks.find(address);
            if(it!=rt().heap_blocks.end())heap_erase_block(it);
        };
    }
    try{rt().spawn_thread(c,entry,param,teb,top,block,obj);}
    catch(const std::system_error& error){
        rt().tls_tebs.erase(teb);heap_erase_block(rt().heap_blocks.find(block));
        if(error.code()==std::errc::resource_unavailable_try_again)return file_fail(c,b,8,6);
        throw;
    }
    catch(...){rt().tls_tebs.erase(teb);heap_erase_block(rt().heap_blocks.find(block));throw;}
    const auto handle=rt().next_sync_handle++;rt().sync_handles.emplace(handle,obj);
    if(out)cars_store32(b,out,obj->tid);
    std::cerr<<"[THREAD] created tid="<<obj->tid<<" entry=0x"<<std::hex<<entry<<" param=0x"<<param<<" teb=0x"<<teb<<std::dec<<" suspended="<<obj->suspend<<"\n";
    ret(c,b,handle,6);
}
void ExitThread(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    if(!rt().spawn_thread)throw std::runtime_error("ExitThread: no guest scheduler");
    throw GuestThreadExit{arg(c,b,0)};
}
std::shared_ptr<Runtime::SyncObject> thread_handle(u32 handle){
    auto i=rt().sync_handles.find(handle);
    return i!=rt().sync_handles.end()&&i->second->thread?i->second:nullptr;
}
void GetExitCodeThread(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto out=arg(c,b,1),h=arg(c,b,0);
    if(!valid_buffer(out,4))return file_fail(c,b,87,2);
    auto obj=thread_handle(h);
    if(!obj&&h!=0xfffffffeu)return file_fail(c,b,6,2);
    cars_store32(b,out,obj?obj->exit_code:259);ret(c,b,1,2);
}
void ResumeThread(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto obj=thread_handle(arg(c,b,0));
    if(!obj||obj->signaled)return file_fail(c,b,6,1,0xffffffffu);
    auto old=obj->suspend;if(old)--obj->suspend;
    std::cerr<<"[THREAD] resume tid="<<obj->tid<<" previous="<<old<<"\n";ret(c,b,old,1);
}
void SuspendThread(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto obj=thread_handle(arg(c,b,0));
    if(!obj||obj->signaled)return file_fail(c,b,6,1,0xffffffffu);
    if(obj->suspend>=127)return file_fail(c,b,87,1,0xffffffffu);
    ret(c,b,obj->suspend++,1);
}
void SetThreadPriority(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto h=arg(c,b,0);int p=static_cast<int>(arg(c,b,1));
    if(p!=-15&&p!=-2&&p!=-1&&p!=0&&p!=1&&p!=2&&p!=15)return file_fail(c,b,87,2);
    auto obj=thread_handle(h);
    if(!obj||obj->signaled)return file_fail(c,b,6,2);
    obj->priority=p;ret(c,b,1,2);
}
void WaitForSingleObject(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);wait_objects(c,b,false);}
void WaitForMultipleObjects(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);wait_objects(c,b,true);}

// Only C: is actually mounted in the virtual filesystem. Do not invent
// optical drives, volume identities, or media contents.
void GetLogicalDrives(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    if(rt().trace)std::cerr<<"[DRIVE] mounted C: (game directory)\n";
    ret(c,b,1u<<2,0);
}
void GetDriveTypeA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    std::string path;
    if(!registry_string(b,arg(c,b,0),path))return ret(c,b,0,1);
    std::replace(path.begin(),path.end(),'/', '\\');
    const bool mounted=!arg(c,b,0)||lower(path)=="c:\\";
    if(rt().trace)std::cerr<<"[DRIVE] type "<<path<<" = "<<(mounted?3:1)<<"\n";
    ret(c,b,mounted?3u:1u,1);
}
void GetDiskFreeSpaceExA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto input=arg(c,b,0),avail=arg(c,b,1),total=arg(c,b,2),free=arg(c,b,3);
    if((avail&&!valid_buffer(avail,8))||(total&&!valid_buffer(total,8))||(free&&!valid_buffer(free,8)))return file_fail(c,b,87,4);
    std::string path;
    if(!registry_string(b,input,path))return file_fail(c,b,87,4);
    const auto dir=resolve_guest_path(input?path:".");
    std::error_code ec;
    if(dir.empty()||!std::filesystem::is_directory(dir,ec))return file_fail(c,b,3,4);
    struct statvfs info{};
    if(statvfs(dir.c_str(),&info)!=0)return file_fail(c,b,file_error(errno),4);
    const auto unit=std::uint64_t(info.f_frsize?info.f_frsize:info.f_bsize);
    if(avail)store_u64(b,avail,unit*info.f_bavail);
    if(total)store_u64(b,total,unit*info.f_blocks);
    if(free)store_u64(b,free,unit*info.f_bfree);
    ret(c,b,1,4);
}
void CreateDirectoryA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto p=arg(c,b,0);std::string name;
    if(!p||!registry_string(b,p,name)||name.empty())return file_fail(c,b,87,2);
    const auto dir=resolve_guest_path(file_name(b,p,false),true);
    if(dir.empty())return file_fail(c,b,3,2);
    if(mkdir(dir.c_str(),0700)!=0)return file_fail(c,b,errno==EEXIST?183:file_error(errno),2);
    ret(c,b,1,2);
}
void RemoveDirectoryA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto p=arg(c,b,0);std::string name;
    if(!p||!registry_string(b,p,name)||name.empty())return file_fail(c,b,87,1);
    const auto dir=resolve_guest_path(file_name(b,p,false));
    if(dir.empty())return file_fail(c,b,3,1);
    if(dir==rt().game_root||dir==(rt().game_root/rt().game_cwd))return file_fail(c,b,5,1);
    if(rmdir(dir.c_str())!=0)return file_fail(c,b,errno==ENOTEMPTY?145:file_error(errno),1);
    ret(c,b,1,1);
}

// Read RT_STRING from the original mapped PE32 image, with bounded RVA checks.
void LoadStringA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto mod=arg(c,b,0),id=arg(c,b,1)&0xffffu,out=arg(c,b,2);
    const auto cap=static_cast<std::int32_t>(arg(c,b,3));
    if(cap<=0||!valid_buffer(out,1))return file_fail(c,b,87,4);
    b[out]=0;
    const auto base=rt().image_base,size=rt().image_size;
    auto image=[&](std::uint64_t off,std::uint64_t n){
        return off<=size&&n<=size-off&&std::uint64_t(base)+off+n<=0x100000000ull&&valid_buffer(base+static_cast<u32>(off),static_cast<std::size_t>(n));
    };
    auto word=[&](u32 off){return cars_load_n(b,base+off,2);};
    auto dword=[&](u32 off){return cars_load32(b,base+off);};
    auto missing=[&](u32 err){if(rt().trace)std::cerr<<"[RESOURCE] LoadStringA id="<<id<<" missing error="<<err<<"\n";file_fail(c,b,err,4);};
    if(!base||(mod&&mod!=base))return missing(1812);
    if(!image(0,64)||word(0)!=0x5a4d)return missing(1812);
    const u32 pe=dword(0x3c);
    if(!image(pe,24+120)||dword(pe)!=0x4550||word(pe+24)!=0x10b||word(pe+20)<120||dword(pe+24+92)<3)return missing(1812);
    const u32 root=dword(pe+24+112),len=dword(pe+24+116);
    if(!root||len<16||!image(root,len))return missing(1812);
    auto span=[&](u32 off,u32 n){return off<=len&&n<=len-off;};
    // At each level select numeric type/name; choose neutral language or first numeric language.
    auto child=[&](u32 dir,u32 key,bool language)->std::optional<u32>{
        if(!span(dir,16))return {};
        const u32 count=word(root+dir+12)+word(root+dir+14);
        if(!span(dir+16,count*8))return {};
        std::optional<u32> fallback;
        for(u32 i=0;i<count;++i){
            const u32 p=root+dir+16+i*8,n=dword(p),v=dword(p+4);
            if(n&0x80000000u)continue;
            if(n==key)return v;
            if(language&&!fallback)fallback=v;
        }return fallback;
    };
    if(rt().trace&&span(0,16)){
        const u32 count=word(root+12)+word(root+14);
        std::cerr<<"[RESOURCE] directory RVA=0x"<<std::hex<<root<<" size=0x"<<len<<std::dec<<" types=";
        if(span(16,count*8))for(u32 i=0;i<std::min(count,64u);++i){
            const u32 t=dword(root+16+8*i);
            if(t&0x80000000u)std::cerr<<" named";else std::cerr<<" "<<t;
        }
        std::cerr<<"\n";
    }
    const auto type=child(0,6,false);
    if(!type||!(*type&0x80000000u))return missing(1813);
    const auto block=child(*type&0x7fffffffu,id/16+1,false);
    if(!block||!(*block&0x80000000u))return missing(1814);
    const auto entry=child(*block&0x7fffffffu,0,true);
    if(!entry||(*entry&0x80000000u)||!span(*entry,16))return missing(1815);
    u32 pos=dword(root+*entry),bytes=dword(root+*entry+4);
    if(!image(pos,bytes))return missing(1812);
    for(u32 i=0;i<=id%16;++i){
        if(bytes<2)return missing(1812);
        const u32 count=word(pos);pos+=2;bytes-=2;
        if(count>bytes/2)return missing(1812);
        if(i==id%16){
            const u32 n=std::min(count,static_cast<u32>(cap-1));
            if(!valid_buffer(out,n+1))return file_fail(c,b,87,4);
            std::string message;message.reserve(n);
            for(u32 j=0;j<n;++j){
                const auto ch=word(pos+2*j);unsigned byte=0;
                while(byte<256&&ansi_to_utf16(static_cast<std::uint8_t>(byte))!=ch)++byte;
                message+=byte<256?char(byte):'?';
            }
            std::memcpy(b+out,message.data(),n);b[out+n]=0;
            if(rt().trace)std::cerr<<"[RESOURCE] LoadStringA id="<<id<<" text="<<message<<"\n";
            return ret(c,b,n,4);
        }
        pos+=count*2;bytes-=count*2;
    }
}
// Diagnostic-only: expose the actual dialog and stop rather than automatically
// accept it, skip an error, or pretend a graphical dialog was shown.
void MessageBoxA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    std::string message,title;
    if(!registry_string(b,arg(c,b,1),message)||!registry_string(b,arg(c,b,2),title))
        return file_fail(c,b,87,4);
    std::cerr<<"[DIALOG] "<<title<<": "<<message<<" (flags=0x"<<std::hex<<arg(c,b,3)<<std::dec<<")\n";
    throw std::runtime_error("MessageBoxA: guest dialog requires user interaction: "+title+": "+message);
}

// Enumerate only windows belonging to the runtime's isolated virtual desktop.
// There are no Windows desktop objects before the first successful CreateWindow.
void EnumWindows(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto callback=arg(c,b,0);
    if(!valid_buffer(callback,1))return file_fail(c,b,87,2);
    if(rt().trace)std::cerr<<"[WINDOW] EnumWindows count="<<rt().hwnds.size()<<"\n";
    if(!rt().hwnds.empty()){
        if(!rt().guest_callback)throw std::runtime_error("EnumWindows: guest callback backend required");
        std::vector<u32> handles;
        for(const auto& [hwnd,native]:rt().hwnds){(void)native;handles.push_back(hwnd);}
        std::sort(handles.begin(),handles.end());
        for(const auto hwnd:handles){
            if(!rt().hwnds.contains(hwnd))continue;
            const std::array<u32,2> args{hwnd,arg(c,b,1)};
            if(!rt().guest_callback(c,callback,args))return ret(c,b,0,2);
        }
    }
    ret(c,b,1,2);
}
void GetWindowTextA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto hwnd=arg(c,b,0),out=arg(c,b,1);
    const auto cap=static_cast<std::int32_t>(arg(c,b,2));
    if(cap<=0||!valid_buffer(out,1))return file_fail(c,b,87,3);
    const auto it=rt().window_titles.find(hwnd);
    if(!rt().hwnds.contains(hwnd)||it==rt().window_titles.end()){b[out]=0;return file_fail(c,b,1400,3);}
    const auto n=std::min<std::size_t>(it->second.size(),cap-1);
    if(!valid_buffer(out,n+1))return file_fail(c,b,87,3);
    std::memcpy(b+out,it->second.data(),n);b[out+n]=0;ret(c,b,static_cast<u32>(n),3);
}
void DestroyWindow(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto hwnd=arg(c,b,0);
    const auto it=rt().hwnds.find(hwnd);
    if(it==rt().hwnds.end()||!rt().window)return file_fail(c,b,1400,1);
    rt().window->destroy(it->second);rt().hwnds.erase(it);rt().window_titles.erase(hwnd);rt().window_rects.erase(hwnd);rt().window_procs.erase(hwnd);rt().window_visible.erase(hwnd);rt().window_minimized.erase(hwnd);rt().window_dirty.erase(hwnd);
    ret(c,b,1,1);
}

// Guest Windows namespace only: no Android system files exposed.
void GetSystemDirectoryA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    constexpr char path[]="C:\\Windows\\System32";
    const auto out=arg(c,b,0),cap=arg(c,b,1);
    if(cap<sizeof(path))return ret(c,b,sizeof(path),2);
    if(!valid_buffer(out,sizeof(path)))return file_fail(c,b,87,2);
    std::memcpy(b+out,path,sizeof(path));
    if(rt().trace)std::cerr<<"[SYSTEM] virtual system directory "<<path<<" (HLE modules only)\n";
    ret(c,b,sizeof(path)-1,2);
}
void GetUserDefaultLCID(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    // Consistent with the existing en-US / CP1252 compatibility profile.
    ret(c,b,0x409,0);
}
void IsValidLocale(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto id=arg(c,b,0),flags=arg(c,b,1);
    if(!flags||(flags&~3u))return file_fail(c,b,87,2);
    ret(c,b,id!=0&&supported_locale(id),2);
}
void OutputDebugStringA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    std::string msg;
    if(!arg(c,b,0)||!registry_string(b,arg(c,b,0),msg))return file_fail(c,b,87,1);
    if(rt().trace)std::cerr<<"[DEBUG] "<<msg<<"\n";
    ret(c,b,0,1);
}
// Current GuestSpace maps every valid region read/write. Revisit when page
// protections are implemented; this checks mappings, not host pointers.
void IsBadReadPtr(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    ret(c,b,!valid_buffer(arg(c,b,0),arg(c,b,1)),2);
}
void IsBadWritePtr(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    ret(c,b,!valid_buffer(arg(c,b,0),arg(c,b,1)),2);
}

// Same-process handles only. Preserve underlying object and shared file offset.
void DuplicateHandle(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto source=arg(c,b,1),out=arg(c,b,3),flags=arg(c,b,6);
    if(arg(c,b,0)!=0xffffffffu||arg(c,b,2)!=0xffffffffu)return file_fail(c,b,6,7);
    if(!valid_buffer(out,4)||arg(c,b,5)||!(flags&2u)||(flags&~3u))return file_fail(c,b,87,7);
    u32 result=0;
    if(auto f=rt().file_handles.find(source);f!=rt().file_handles.end()){
        result=rt().next_file_handle++;rt().file_handles.emplace(result,f->second);
        if(rt().overlapped_handles.contains(source))rt().overlapped_handles.insert(result);
        if(auto pos=rt().archive_positions.find(source);pos!=rt().archive_positions.end())
            rt().archive_positions.emplace(result,pos->second);
        if(flags&1){rt().archive_positions.erase(source);rt().overlapped_handles.erase(source);rt().file_handles.erase(f);}
    }else{
        std::lock_guard lock(rt().sync_mutex);
        auto it=rt().sync_handles.find(source);
        std::shared_ptr<Runtime::SyncObject> obj;
        if(source==0xfffffffeu){
            auto t=rt().threads_by_tid.find(cars_load32(b,cars_fs_base(c)+0x24));
            if(t!=rt().threads_by_tid.end())obj=t->second;
        }else if(it!=rt().sync_handles.end())obj=it->second;
        if(!obj)return file_fail(c,b,6,7);
        result=rt().next_sync_handle++;rt().sync_handles.emplace(result,obj);
        if((flags&1)&&it!=rt().sync_handles.end())rt().sync_handles.erase(it);
    }
    cars_store32(b,out,result);ret(c,b,1,7);
}
void CancelIo(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    if(guest_fd(arg(c,b,0))<0)return file_fail(c,b,6,1);
    // All supported file requests are synchronous; no outstanding request exists.
    ret(c,b,1,1);
}
void IsBadCodePtr(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto p=arg(c,b,0);
    const bool code=std::any_of(rt().code_regions.begin(),rt().code_regions.end(),[&](const auto& region){return p>=region.first&&p<region.end;});
    ret(c,b,!(code||rt().api_labels.contains(p)),1);
}
void TerminateProcess(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    if(arg(c,b,0)!=0xffffffffu)return file_fail(c,b,6,2);
    throw GuestExit{static_cast<int>(arg(c,b,1))};
}
// The locale profile is the same explicit en-US profile as GetACP and LCMapString.
void locale_info(X86Context& c,std::uint8_t* b,bool wide){
    const auto id=arg(c,b,0),raw=arg(c,b,1),out=arg(c,b,2);
    const auto cap=static_cast<std::int32_t>(arg(c,b,3));
    if(!supported_locale(id)||id==0x7f||cap<0)return file_fail(c,b,87,4);
    const u32 kind=raw&0xffffu;
    if(raw&~(0x80000000u|0x40000000u|0x20000000u|0xffffu))return file_fail(c,b,1004,4);
    const char* value=nullptr;
    switch(kind){
    case 1:value="0409";break;case 2:value="English (United States)";break;
    case 3:value="ENU";break;case 4:value="English";break;
    case 5:value="1";break;case 6:value="United States";break;
    case 7:value="USA";break;case 8:value="United States";break;
    case 9:value="0409";break;case 10:value="1";break;case 11:value="437";break;
    case 12:value=",";break;case 13:value="0";break;case 14:value=".";break;
    case 15:value=",";break;case 16:value="3;0";break;case 17:value="2";break;
    case 18:value="1";break;case 19:value="0123456789";break;
    case 20:value="$";break;case 21:value="USD";break;case 22:value=".";break;
    case 23:value=",";break;case 24:value="3;0";break;case 25:value="2";break;
    case 26:value="2";break;case 27:value="0";break;case 28:value="0";break;
    case 29:value="/";break;case 30:value=":";break;case 31:value="M/d/yyyy";break;
    case 32:value="dddd, MMMM d, yyyy";break;case 33:value="0";break;
    case 34:value="0";break;case 35:value="0";break;case 36:value="1";break;
    case 37:value="0";break;case 38:value="0";break;case 39:value="0";break;
    case 40:value="AM";break;case 41:value="PM";break;
    case 0x1004:value="1252";break;
    case 0x1003:value="h:mm:ss tt";break;
    case 0x59:value="+";break;case 0x51:value="-";break;
    default:return file_fail(c,b,1004,4);
    }
    if(raw&0x20000000u){
        if(kind==1||kind==9)return file_fail(c,b,1004,4);
        char* end=nullptr;const auto n=std::strtoul(value,&end,10);
        if(!*value||*end)return file_fail(c,b,1004,4);
        const u32 need=wide?2:4;
        if(!cap)return ret(c,b,need,4);
        if(static_cast<u32>(cap)<need)return file_fail(c,b,122,4);
        if(!valid_buffer(out,4))return file_fail(c,b,87,4);
        cars_store32(b,out,static_cast<u32>(n));return ret(c,b,need,4);
    }
    const u32 need=static_cast<u32>(std::strlen(value)+1),stride=wide?2:1;
    if(!cap)return ret(c,b,need,4);
    if(static_cast<u32>(cap)<need)return file_fail(c,b,122,4);
    if(!valid_buffer(out,need*stride))return file_fail(c,b,87,4);
    for(u32 i=0;i<need;++i)cars_store_n(b,out+i*stride,static_cast<unsigned char>(value[i]),stride);
    ret(c,b,need,4);
}
void GetLocaleInfoA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);locale_info(c,b,false);}
void GetLocaleInfoW(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);locale_info(c,b,true);}
// Limited collation: ASCII alphanumeric strings, optionally ignoring case.
// Reject unsupported collation rather than claim full Windows NLS equivalence.
void compare_string(X86Context& c,std::uint8_t* b,bool wide){
    const auto flags=arg(c,b,1)&~0x40000000u;
    if(!supported_locale(arg(c,b,0))||(flags&~1u))return file_fail(c,b,1004,6);
    auto read=[&](u32 p,std::int32_t n,std::vector<u32>& v){
        if(!p||!n||n< -1||n>1048576)return false;
        const u32 stride=wide?2:1,limit=n<0?1048576u:static_cast<u32>(n);
        for(u32 i=0;i<limit;++i){
            const auto offset=std::uint64_t(p)+std::uint64_t(i)*stride;
            if(offset>0xffffffffu||!valid_buffer(static_cast<u32>(offset),stride))return false;
            const auto ch=cars_load_n(b,static_cast<u32>(offset),stride);
            if(!ch)return true;
            if(!((ch>='A'&&ch<='Z')||(ch>='a'&&ch<='z')||(ch>='0'&&ch<='9')||ch==' '))return false;
            v.push_back((flags&1)&&ch>='A'&&ch<='Z'?ch+32:ch);
        }return n>=0;
    };
    std::vector<u32> a,d;
    if(!read(arg(c,b,2),static_cast<std::int32_t>(arg(c,b,3)),a)||!read(arg(c,b,4),static_cast<std::int32_t>(arg(c,b,5)),d))return file_fail(c,b,87,6);
    ret(c,b,a<d?1:a==d?2:3,6);
}
void CompareStringA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);compare_string(c,b,false);}
void CompareStringW(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);compare_string(c,b,true);}
// SystemParametersInfoA: maintain virtual desktop state per guest process.
void LoadIconA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto mod=arg(c,b,0),id=arg(c,b,1);
    // The diagnostic desktop stores a shared icon resource handle, not a decoded bitmap.
    if(!id||id>0xffff)return file_fail(c,b,1814,2);
    bool found=false;
    if(!mod){
        found=id>=32512&&id<=32518;
    }else if(mod==rt().image_base){
        const auto size=rt().image_size;
        auto image=[&](std::uint64_t off,std::uint64_t n){return off<=size&&n<=size-off&&std::uint64_t(mod)+off+n<=0x100000000ull&&valid_buffer(mod+static_cast<u32>(off),static_cast<std::size_t>(n));};
        auto w=[&](u32 off){return cars_load_n(b,mod+off,2);};
        auto d=[&](u32 off){return cars_load32(b,mod+off);};
        if(image(0,64)&&w(0)==0x5a4d){
            const auto pe=d(0x3c);
            if(image(pe,144)&&d(pe)==0x4550&&w(pe+24)==0x10b&&w(pe+20)>=120&&d(pe+116)>=3){
                const auto root=d(pe+136),len=d(pe+140);
                if(root&&len>=16&&image(root,len)){
                    auto span=[&](u32 o,u32 n){return o<=len&&n<=len-o;};
                    auto child=[&](u32 dir,u32 key,bool lang)->std::optional<u32>{
                        if(!span(dir,16))return {};
                        const u32 count=w(root+dir+12)+w(root+dir+14);
                        if(!span(dir+16,count*8))return {};
                        std::optional<u32> fallback;
                        for(u32 i=0;i<count;++i){
                            const auto p=root+dir+16+8*i,n=d(p),v=d(p+4);
                            if(n&0x80000000u)continue;
                            if(n==key)return v;
                            if(lang&&!fallback)fallback=v;
                        }return fallback;
                    };
                    auto type=child(0,14,false); // RT_GROUP_ICON
                    if(type&&(*type&0x80000000u)){
                        auto item=child(*type&0x7fffffffu,id,false);
                        if(item&&(*item&0x80000000u)){
                            auto entry=child(*item&0x7fffffffu,0,true);
                            if(entry&&!(*entry&0x80000000u)&&span(*entry,16)){
                                const auto pos=d(root+*entry),bytes=d(root+*entry+4);
                                found=bytes>=6&&image(pos,bytes)&&w(pos)==0&&w(pos+2)==1&&w(pos+4)>0&&6u+14u*w(pos+4)<=bytes;
                            }
                        }
                    }
                }
            }
        }
    }
    if(!found){if(rt().trace)std::cerr<<"[RESOURCE] LoadIconA missing id="<<id<<"\n";return file_fail(c,b,1814,2);}
    auto [it,inserted]=rt().icons.try_emplace({mod,id},0);
    if(inserted){it->second=rt().next_icon;rt().next_icon+=4;}
    if(rt().trace)std::cerr<<"[RESOURCE] LoadIconA id="<<id<<" handle="<<it->second<<"\n";
    ret(c,b,it->second,2);
}
void register_class_ex(X86Context& c,std::uint8_t* b,bool wide){
    const auto p=arg(c,b,0);
    if(!valid_buffer(p,48)||cars_load32(b,p)!=48)return file_fail(c,b,87,1);
    const auto proc=cars_load32(b,p+8),instance=cars_load32(b,p+20),name=cars_load32(b,p+40);
    std::string key;
    if(!proc||!valid_buffer(proc,1)||!name)return file_fail(c,b,87,1);
    if(wide){if(!valid_buffer(name,2))return file_fail(c,b,87,1);key=file_name(b,name,true);}
    else if(!registry_string(b,name,key))return file_fail(c,b,87,1);
    if(key.empty())return file_fail(c,b,87,1);
    key=lower(key);
    if(rt().window_classes.contains(key)||key=="static")return file_fail(c,b,1410,1);
    if(rt().next_class_atom>0xffff)return file_fail(c,b,8,1);
    const auto atom=rt().next_class_atom++;
    rt().window_classes.emplace(key,Runtime::WindowClass{atom,instance,proc,cars_load32(b,p+4),cars_load32(b,p+24)});
    if(rt().trace)std::cerr<<"[WINDOW] registered "<<key<<" proc=0x"<<std::hex<<proc<<std::dec<<"\n";
    ret(c,b,atom,1);
}
void RegisterClassExA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);register_class_ex(c,b,false);}
void RegisterClassExW(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);register_class_ex(c,b,true);}
void DefWindowProcA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto hwnd=arg(c,b,0),msg=arg(c,b,1);
    if(!rt().hwnds.contains(hwnd))return file_fail(c,b,1400,4);
    // Default semantics for the window lifecycle subset; other messages remain diagnostic.
    switch(msg){
        case 0x81:return ret(c,b,1,4); // WM_NCCREATE
        case 0x0f:rt().window_dirty.erase(hwnd);return ret(c,b,0,4); // default WM_PAINT in the virtual desktop
        case 0x14:return ret(c,b,0,4); // no GDI background brush renderer
        case 1:case 2:case 0x82:case 3:case 5:case 0x18:return ret(c,b,0,4);
        default:throw std::runtime_error("DefWindowProcA: unsupported message "+std::to_string(msg));
    }
}
void ShowWindow(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto hwnd=arg(c,b,0),cmd=arg(c,b,1);
    auto it=rt().window_visible.find(hwnd);
    if(it==rt().window_visible.end()||cmd>11)return ret(c,b,0,2);
    const bool old=it->second;it->second=cmd!=0;
    if(cmd!=0){rt().window_minimized[hwnd]=(cmd==2||cmd==6||cmd==7||cmd==11);rt().window_dirty.insert(hwnd);}
    // Android owns the native surface; this is virtual window visibility.
    if(rt().trace)std::cerr<<"[WINDOW] ShowWindow hwnd="<<hwnd<<" cmd="<<cmd<<"\n";
    ret(c,b,old,2);
}
// Cursor/input state is local to the virtual desktop, never the Android system.
void ShowCursor(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& count=rt().cursor_display_count;
    if(arg(c,b,0)){if(count<std::numeric_limits<std::int32_t>::max())++count;}
    else if(count>std::numeric_limits<std::int32_t>::min())--count;
    if(rt().trace)std::cerr<<"[WINDOW] ShowCursor count="<<count<<"\n";
    ret(c,b,static_cast<u32>(count),1);
}
void SetCursorPos(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto& d=rt().desktop;
    rt().cursor_pos={static_cast<u32>(std::clamp(static_cast<std::int32_t>(arg(c,b,0)),0,static_cast<int>(d.width)-1)),
                     static_cast<u32>(std::clamp(static_cast<std::int32_t>(arg(c,b,1)),0,static_cast<int>(d.height)-1))};
    ret(c,b,1,2);
}
void GetKeyboardState(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto out=arg(c,b,0);
    if(!valid_buffer(out,256))return file_fail(c,b,87,1);
    if(rt().window)rt().window->read_keyboard(rt().directinput_keys,rt().keyboard_state);
    std::memcpy(b+out,rt().keyboard_state.data(),256);ret(c,b,1,1);
}
void IsIconic(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto it=rt().window_minimized.find(arg(c,b,0));
    ret(c,b,it!=rt().window_minimized.end()&&it->second,1);
}
void SetWindowPos(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto hwnd=arg(c,b,0),flags=arg(c,b,6);
    auto it=rt().window_rects.find(hwnd);
    if(!rt().hwnds.contains(hwnd)||it==rt().window_rects.end())return file_fail(c,b,1400,7);
    auto& rect=it->second;
    if(!(flags&1)&&(static_cast<std::int32_t>(arg(c,b,4))<0||static_cast<std::int32_t>(arg(c,b,5))<0))return file_fail(c,b,87,7);
    if(!(flags&2)){rect[0]=arg(c,b,2);rect[1]=arg(c,b,3);}
    if(!(flags&1)){rect[2]=arg(c,b,4);rect[3]=arg(c,b,5);}
    if(flags&0x40)rt().window_visible[hwnd]=true;
    if(flags&0x80)rt().window_visible[hwnd]=false;
    if(!(flags&8))rt().window_dirty.insert(hwnd);
    // Android surface geometry is owned by the host; this updates guest geometry only.
    if(rt().trace)std::cerr<<"[WINDOW] SetWindowPos virtual "<<rect[2]<<"x"<<rect[3]<<" flags="<<flags<<"\n";
    ret(c,b,1,7);
}
void UpdateWindow(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto hwnd=arg(c,b,0);
    if(!rt().hwnds.contains(hwnd))return file_fail(c,b,1400,1);
    const auto proc=rt().window_procs[hwnd];
    if(rt().window_dirty.contains(hwnd)&&proc){
        if(!rt().guest_callback)throw std::runtime_error("UpdateWindow: guest callback backend required");
        const std::array<u32,4> args{hwnd,0x0f,0,0};rt().guest_callback(c,proc,args);
    }
    rt().window_dirty.erase(hwnd);ret(c,b,1,1);
}
void DispatchMessageA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto p=arg(c,b,0);
    if(!valid_buffer(p,28))return file_fail(c,b,87,1);
    const auto hwnd=cars_load32(b,p),msg=cars_load32(b,p+4);
    if(!hwnd||msg==0x12)return ret(c,b,0,1);
    if(!rt().hwnds.contains(hwnd))return file_fail(c,b,1400,1);
    const auto proc=rt().window_procs[hwnd];
    if(!proc)return ret(c,b,0,1);
    if(!rt().guest_callback)throw std::runtime_error("DispatchMessageA: guest callback backend required");
    const std::array<u32,4> args{hwnd,msg,cars_load32(b,p+8),cars_load32(b,p+12)};
    const auto result=rt().guest_callback(c,proc,args);
    ret(c,b,result,1);
}
void TranslateMessage(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto p=arg(c,b,0);
    if(!valid_buffer(p,28))return file_fail(c,b,87,1);
    const auto msg=cars_load32(b,p+4);
    if(msg==0x100||msg==0x101||msg==0x104||msg==0x105)
        throw std::runtime_error("TranslateMessage: keyboard character queue not implemented");
    ret(c,b,0,1);
}
void UnregisterClassA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto cls=arg(c,b,0),instance=arg(c,b,1);
    std::string key;
    if(cls&&cls<=0xffff){for(const auto& [n,v]:rt().window_classes)if(v.atom==cls){key=n;break;}}
    else if(!cls||!registry_string(b,cls,key))return file_fail(c,b,87,2);
    auto it=rt().window_classes.find(lower(key));
    if(it==rt().window_classes.end()||it->second.instance!=instance)return file_fail(c,b,1411,2);
    for(const auto& [hwnd,proc]:rt().window_procs)if(proc==it->second.procedure&&rt().hwnds.contains(hwnd))return file_fail(c,b,1412,2);
    rt().window_classes.erase(it);ret(c,b,1,2);
}
// DirectInput 8 PE32 COM ABI. Virtual keyboard and mouse only; no fake gamepads.
constexpr u32 di_invalid=0x80070057u,di_nointerface=0x80004002u,
    di_unsupported=0x80004001u,di_notregistered=0x80040154u,di_unacquired=0x8007000cu,
    di_acquired=0x800700aau,di_notinitialized=0x80070015u,di_oom=0x8007000eu;
using InputGuid=std::array<std::uint8_t,16>;
constexpr InputGuid di_iunknown{0,0,0,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46};
constexpr InputGuid di_factory_guid{0x30,0x80,0x79,0xbf,0x3a,0x48,0xa2,0x4d,0xaa,0x99,0x5d,0x64,0xed,0x36,0x97,0x00};
constexpr InputGuid di_device_guid{0x80,0x10,0xd4,0x54,0x15,0xdc,0x33,0x48,0xa4,0x1b,0x74,0x8f,0x73,0xa3,0x81,0x79};
constexpr InputGuid di_mouse_guid{0x60,0x2b,0x1d,0x6f,0xa0,0xd5,0xcf,0x11,0xbf,0xc7,0x44,0x45,0x53,0x54,0,0};
constexpr InputGuid di_keyboard_guid{0x61,0x2b,0x1d,0x6f,0xa0,0xd5,0xcf,0x11,0xbf,0xc7,0x44,0x45,0x53,0x54,0,0};
bool di_guid(std::uint8_t* b,u32 p,const InputGuid& g){return valid_buffer(p,g.size())&&!std::memcmp(b+p,g.data(),g.size());}
Runtime::InputObject& di_obj(X86Context& c,std::uint8_t* b){
    const auto it=rt().input_objects.find(arg(c,b,0));
    if(it==rt().input_objects.end())throw std::runtime_error("DirectInput invalid this");
    return it->second;
}
u32 di_alloc(u32 size){
    auto& r=rt();
    if(r.heap>r.heap_end||size>r.heap_end-r.heap||!valid_buffer(r.heap,size))return 0;
    const auto p=r.heap;r.heap+=size;std::memset(r.base+p,0,size);return p;
}
u32 di_make(unsigned kind);
template<unsigned slot> void di_missing(X86Context&,std::uint8_t*) {
    throw std::runtime_error("DirectInput unimplemented COM slot "+std::to_string(slot));
}
void di_query(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);const auto id=arg(c,b,1),out=arg(c,b,2);
    if(!valid_buffer(out,4))return ret(c,b,di_invalid,3);
    cars_store32(b,out,0);
    if(!di_guid(b,id,di_iunknown)&&!di_guid(b,id,o.kind?di_device_guid:di_factory_guid))return ret(c,b,di_nointerface,3);
    ++o.refs;cars_store32(b,out,arg(c,b,0));ret(c,b,0,3);
}
void di_addref(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);ret(c,b,++di_obj(c,b).refs,1);}
void di_release(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto g=arg(c,b,0),n=--di_obj(c,b).refs;
    if(!n){cars_store32(b,g,0);rt().input_objects.erase(g);}
    ret(c,b,n,1);
}
void di_create_device(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);const auto id=arg(c,b,1),out=arg(c,b,2);
    if(o.kind||!valid_buffer(out,4))return ret(c,b,di_invalid,4);
    cars_store32(b,out,0);
    if(arg(c,b,3))return ret(c,b,0x80040110u,4);
    const unsigned kind=di_guid(b,id,di_keyboard_guid)?1:di_guid(b,id,di_mouse_guid)?2:0;
    if(!kind)return ret(c,b,di_notregistered,4);
    const auto obj=di_make(kind);
    if(!obj)return ret(c,b,di_oom,4);
    cars_store32(b,out,obj);
    if(rt().trace)std::cerr<<"[DINPUT] CreateDevice "<<(kind==1?"keyboard":"mouse")<<"\n";
    ret(c,b,0,4);
}
void di_write_info(std::uint8_t* b,u32 p,u32 size,unsigned kind){
    std::memset(b+p,0,size);cars_store32(b,p,size);
    const auto& guid=kind==1?di_keyboard_guid:di_mouse_guid;
    std::memcpy(b+p+4,guid.data(),16);std::memcpy(b+p+20,guid.data(),16);
    cars_store32(b,p+36,kind==1?0x113u:0x112u);
    const char* name=kind==1?"Virtual keyboard":"Virtual mouse";
    std::memcpy(b+p+40,name,std::strlen(name)+1);std::memcpy(b+p+300,name,std::strlen(name)+1);
}
void di_enum_devices(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);const auto type=arg(c,b,1),cb=arg(c,b,2);
    if(o.kind||!valid_buffer(cb,1))return ret(c,b,di_invalid,5);
    // DI8DEVCLASS_GAMECTRL has no devices until a gamepad backend is wired.
    if(type==4||type==0x14||type==0x15||type==0x16||type==0x17||type==0x18)return ret(c,b,0,5);
    if(type!=0&&type!=2&&type!=3&&type!=0x12&&type!=0x13)return ret(c,b,di_invalid,5);
    if(!rt().guest_callback)throw std::runtime_error("DirectInput EnumDevices requires callback backend");
    if(c.esp<580||!valid_buffer(c.esp-580,580))return ret(c,b,di_invalid,5);
    auto nested=c;nested.esp-=580;
    for(unsigned kind=1;kind<=2;++kind){
        if(type&&type!=(kind==1?3u:2u)&&type!=(kind==1?0x13u:0x12u))continue;
        di_write_info(b,nested.esp,580,kind);
        const std::array<u32,2> args{nested.esp,arg(c,b,3)};
        if(!rt().guest_callback(nested,cb,args))break;
    }
    ret(c,b,0,5);
}
void di_status(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    di_obj(c,b);const auto p=arg(c,b,1);
    ret(c,b,di_guid(b,p,di_keyboard_guid)||di_guid(b,p,di_mouse_guid)?0:di_notregistered,2);
}
void di_caps(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);const auto p=arg(c,b,1);
    if(!o.kind||!valid_buffer(p,4))return ret(c,b,di_invalid,2);
    const auto size=cars_load32(b,p);
    if((size!=24&&size!=44)||!valid_buffer(p,size))return ret(c,b,di_invalid,2);
    std::memset(b+p,0,size);cars_store32(b,p,size);cars_store32(b,p+4,1);
    cars_store32(b,p+8,o.kind==1?0x113:0x112);cars_store32(b,p+12,o.kind==1?0:3);
    cars_store32(b,p+16,o.kind==1?256:3);ret(c,b,0,2);
}
void di_format(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);const auto p=arg(c,b,1);
    if(o.acquired)return ret(c,b,di_acquired,2);
    if(!o.kind||!valid_buffer(p,24)||cars_load32(b,p)!=24||cars_load32(b,p+4)!=16)return ret(c,b,di_invalid,2);
    const auto size=cars_load32(b,p+12),count=cars_load32(b,p+16),entries=cars_load32(b,p+20);
    if(!size||size>4096||count>1024||!valid_buffer(entries,count*16))return ret(c,b,di_invalid,2);
    // Standard DI keyboard/mouse formats only; reject custom layouts rather than miswrite state.
    if((o.kind==1&&size!=256)||(o.kind==2&&size!=16&&size!=20))return ret(c,b,di_unsupported,2);
    for(u32 i=0;i<count;++i)if(cars_load32(b,entries+16*i+4)>=size)return ret(c,b,di_invalid,2);
    o.format_size=size;ret(c,b,0,2);
}
void di_cooperative(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);const auto hwnd=arg(c,b,1),flags=arg(c,b,2);
    if(!o.kind||!rt().hwnds.contains(hwnd)||((flags&3)!=1&&(flags&3)!=2)||((flags&12)!=4&&(flags&12)!=8))return ret(c,b,di_invalid,3);
    if(o.acquired)return ret(c,b,di_acquired,3);
    o.hwnd=hwnd;o.cooperative=flags;ret(c,b,0,3);
}
void di_acquire(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);if(!o.kind||!o.format_size||!o.cooperative)return ret(c,b,di_notinitialized,1);
    const auto old=o.acquired;o.acquired=true;ret(c,b,old?1:0,1);
}
void di_unacquire(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);auto& o=di_obj(c,b);const auto old=o.acquired;o.acquired=false;ret(c,b,old?0:1,1);}
void di_state(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);const auto size=arg(c,b,1),p=arg(c,b,2);
    if(!o.acquired)return ret(c,b,di_unacquired,3);
    if(size!=o.format_size||!valid_buffer(p,size))return ret(c,b,di_invalid,3);
    if(o.kind==1){if(rt().window)rt().window->read_keyboard(rt().directinput_keys,rt().keyboard_state);std::memcpy(b+p,rt().directinput_keys.data(),size);}
    else std::memset(b+p,0,size); // virtual mouse currently has no physical events
    ret(c,b,0,3);
}
void di_property(X86Context& c,std::uint8_t* b,bool set){
    auto& o=di_obj(c,b);const auto id=arg(c,b,1),p=arg(c,b,2);
    if(!valid_buffer(p,20)||cars_load32(b,p)!=20||cars_load32(b,p+4)!=16)return ret(c,b,di_invalid,3);
    if(id!=1||cars_load32(b,p+12)!=0)return ret(c,b,di_unsupported,3); // DIPROP_BUFFERSIZE
    if(set){if(o.acquired)return ret(c,b,di_acquired,3);o.buffer_size=std::min(cars_load32(b,p+16),4096u);}
    else cars_store32(b,p+16,o.buffer_size);
    ret(c,b,0,3);
}
void di_getprop(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);di_property(c,b,false);}
void di_setprop(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);di_property(c,b,true);}
void di_data(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);const auto stride=arg(c,b,1),count=arg(c,b,3);
    if(!o.acquired)return ret(c,b,di_unacquired,5);
    if(!valid_buffer(count,4)||(stride!=16&&stride!=20))return ret(c,b,di_invalid,5);
    if(!o.buffer_size)return ret(c,b,0x80040216u,5);
    cars_store32(b,count,0);ret(c,b,0,5); // no pending virtual events
}
void di_info(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto& o=di_obj(c,b);const auto p=arg(c,b,1);
    if(!o.kind||!valid_buffer(p,4))return ret(c,b,di_invalid,2);
    const auto size=cars_load32(b,p);
    if((size!=560&&size!=580)||!valid_buffer(p,size))return ret(c,b,di_invalid,2);
    di_write_info(b,p,size,o.kind);ret(c,b,0,2);
}
void di_poll(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);ret(c,b,di_obj(c,b).acquired?0:di_unacquired,1);}
void di_event(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);di_obj(c,b);ret(c,b,arg(c,b,1)?di_unsupported:0,2);}
template<std::size_t... I> auto di_default(std::index_sequence<I...>){return std::array<X86Handler,sizeof...(I)>{&di_missing<I>...};}
u32 di_make(unsigned kind){
    auto& vt=kind?rt().input_device_vtbl:rt().input_factory_vtbl;
    if(!vt){
        auto h=di_default(std::make_index_sequence<32>{});
        h[0]=di_query;h[1]=di_addref;h[2]=di_release;
        if(kind){h[3]=di_caps;h[5]=di_getprop;h[6]=di_setprop;h[7]=di_acquire;h[8]=di_unacquire;h[9]=di_state;h[10]=di_data;h[11]=di_format;h[12]=di_event;h[13]=di_cooperative;h[15]=di_info;h[25]=di_poll;}
        else{h[3]=di_create_device;h[4]=di_enum_devices;h[5]=di_status;}
        const unsigned count=kind?32:11;
        vt=di_alloc(count*4);if(!vt)return 0;
        for(unsigned i=0;i<count;++i){const auto thunk=alloc_thunk(rt(),h[i]);cars_store32(rt().base,vt+4*i,thunk);if(rt().trace)rt().api_labels[thunk]=std::string(kind?"IDirectInputDevice8A":"IDirectInput8A")+" slot "+std::to_string(i);}
    }
    const auto g=di_alloc(4);if(!g)return 0;
    cars_store32(rt().base,g,vt);rt().input_objects.emplace(g,Runtime::InputObject{kind});return g;
}
#if (defined(__ANDROID__) && defined(CARS_ANDROID_AUDIO)) || (defined(CARS_HOST_SDL_AUDIO) && !defined(__ANDROID__))
// Audio bridge needs the indexed heap helpers, defined below.
#include "hle_dsound_android.inc"
#else
// DirectSound is optional until an Android audio backend is installed.
// Return the documented failure, not S_OK with a fabricated COM pointer.
void DirectSoundCreate8(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const u32 guid=arg(c,b,0),out=arg(c,b,1),outer=arg(c,b,2);
    if(!valid_buffer(out,4))return ret(c,b,0x80070057u,3);
    cars_store32(b,out,0);
    if(outer)return ret(c,b,0x80040110u,3);
    if(guid&&!valid_buffer(guid,16))return ret(c,b,0x80070057u,3);
    if(rt().trace)std::cerr<<"[DSOUND] DirectSoundCreate8: audio backend unavailable; DSERR_NODRIVER (0x88780078)\n";
    ret(c,b,0x88780078u,3);
}
#endif
void DirectInput8Create(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto out=arg(c,b,3);
    if(!valid_buffer(out,4))return ret(c,b,di_invalid,5);
    cars_store32(b,out,0);
    if(arg(c,b,4))return ret(c,b,0x80040110u,5);
    if(arg(c,b,1)!=0x800)return ret(c,b,di_invalid,5);
    if(!di_guid(b,arg(c,b,2),di_factory_guid))return ret(c,b,di_nointerface,5);
    const auto g=di_make(0);if(!g)return ret(c,b,di_oom,5);
    cars_store32(b,out,g);if(rt().trace)std::cerr<<"[DINPUT] DirectInput8Create virtual ANSI backend\n";
    ret(c,b,0,5);
}
// US keyboard (the virtual XP desktop uses en-US). Scan codes are Set 1,
// with E0/E1 prefixes represented in the high byte for MAPVK *_EX.
struct KeyMapping {u32 scan,vk,ch;};
constexpr KeyMapping keymap[]={
 {0x01,0x1b,27},{0x02,'1','1'},{0x03,'2','2'},{0x04,'3','3'},{0x05,'4','4'},
 {0x06,'5','5'},{0x07,'6','6'},{0x08,'7','7'},{0x09,'8','8'},{0x0a,'9','9'},{0x0b,'0','0'},
 {0x0c,0xbd,'-'},{0x0d,0xbb,'='},{0x0e,8,8},{0x0f,9,9},
 {0x10,'Q','Q'},{0x11,'W','W'},{0x12,'E','E'},{0x13,'R','R'},{0x14,'T','T'},
 {0x15,'Y','Y'},{0x16,'U','U'},{0x17,'I','I'},{0x18,'O','O'},{0x19,'P','P'},
 {0x1a,0xdb,'['},{0x1b,0xdd,']'},{0x1c,0x0d,13},{0x1d,0xa2,0},
 {0x1e,'A','A'},{0x1f,'S','S'},{0x20,'D','D'},{0x21,'F','F'},{0x22,'G','G'},
 {0x23,'H','H'},{0x24,'J','J'},{0x25,'K','K'},{0x26,'L','L'},
 {0x27,0xba,';'},{0x28,0xde,39},{0x29,0xc0,96},{0x2a,0xa0,0},{0x2b,0xdc,92},
 {0x2c,'Z','Z'},{0x2d,'X','X'},{0x2e,'C','C'},{0x2f,'V','V'},{0x30,'B','B'},
 {0x31,'N','N'},{0x32,'M','M'},{0x33,0xbc,','},{0x34,0xbe,'.'},{0x35,0xbf,'/'},
 {0x36,0xa1,0},{0x37,0x6a,'*'},{0x38,0xa4,0},{0x39,0x20,32},{0x3a,0x14,0},
 {0x3b,0x70,0},{0x3c,0x71,0},{0x3d,0x72,0},{0x3e,0x73,0},{0x3f,0x74,0},
 {0x40,0x75,0},{0x41,0x76,0},{0x42,0x77,0},{0x43,0x78,0},{0x44,0x79,0},
 {0x45,0x90,0},{0x46,0x91,0},
 {0x47,0x67,'7'},{0x48,0x68,'8'},{0x49,0x69,'9'},{0x4a,0x6d,'-'},
 {0x4b,0x64,'4'},{0x4c,0x65,'5'},{0x4d,0x66,'6'},{0x4e,0x6b,'+'},
 {0x4f,0x61,'1'},{0x50,0x62,'2'},{0x51,0x63,'3'},{0x52,0x60,'0'},{0x53,0x6e,'.'},
 {0x56,0xe2,92},{0x57,0x7a,0},{0x58,0x7b,0},
 {0xe01c,0x0d,13},{0xe01d,0xa3,0},{0xe035,0x6f,'/'},{0xe037,0x2c,0},{0xe038,0xa5,0},
 {0xe047,0x24,0},{0xe048,0x26,0},{0xe049,0x21,0},{0xe04b,0x25,0},{0xe04d,0x27,0},
 {0xe04f,0x23,0},{0xe050,0x28,0},{0xe051,0x22,0},{0xe052,0x2d,0},{0xe053,0x2e,0},
 {0xe05b,0x5b,0},{0xe05c,0x5c,0},{0xe05d,0x5d,0},{0xe11d,0x13,0}
};
void MapVirtualKeyA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    auto code=arg(c,b,0);const auto type=arg(c,b,1);
    u32 result=0;
    if(type==0||type==4||type==2){
        if(code==0x10)code=0xa0;else if(code==0x11)code=0xa2;else if(code==0x12)code=0xa4;
        for(const auto& k:keymap)if(k.vk==code){
            result=type==2?k.ch:type==4?k.scan:k.scan&0xff;break;
        }
    }else if(type==1||type==3){
        for(const auto& k:keymap)if(k.scan==code){result=k.vk;break;}
        if(type==1){
            if(result==0xa0||result==0xa1)result=0x10;
            else if(result==0xa2||result==0xa3)result=0x11;
            else if(result==0xa4||result==0xa5)result=0x12;
        }
    }
    ret(c,b,result,2);
}
void SystemParametersInfoA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto action=arg(c,b,0),value=arg(c,b,1),out=arg(c,b,2),flags=arg(c,b,3);
    auto& d=rt().desktop;
    if(rt().trace)std::cerr<<"[SPI] action="<<action<<" uiParam="<<value<<" pvParam=0x"<<std::hex<<out<<std::dec<<" flags="<<flags<<"\n";
    auto get=[&](u32 v){
        if(!valid_buffer(out,4))return file_fail(c,b,87,4);
        cars_store32(b,out,v);ret(c,b,1,4);
    };
    auto set=[&](u32& dst,u32 v){dst=v;ret(c,b,1,4);};
    auto transfer=[&](auto& data,bool write){
        if(!valid_buffer(out,data.size()*4))return file_fail(c,b,87,4);
        for(unsigned i=0;i<data.size();++i){
            if(write)data[i]=cars_load32(b,out+i*4);
            else cars_store32(b,out+i*4,data[i]);
        }
        ret(c,b,1,4);
    };
    switch(action){
        case 0x01:return get(d.beep);             // SPI_GETBEEP
        case 0x02:return set(d.beep,value!=0);
        case 0x03:return transfer(d.mouse,false); // SPI_GETMOUSE
        case 0x04:return transfer(d.mouse,true);
        case 0x0a:return get(d.keyboard_speed);
        case 0x0b:if(value>31)return file_fail(c,b,87,4);return set(d.keyboard_speed,value);
        case 0x0e:return get(d.screen_saver_timeout);
        case 0x0f:return set(d.screen_saver_timeout,value);
        case 0x10:return get(d.screen_saver_active);
        case 0x11:return set(d.screen_saver_active,value!=0);
        case 0x16:return get(d.keyboard_delay);
        case 0x17:if(value>3)return file_fail(c,b,87,4);return set(d.keyboard_delay,value);
        case 0x2f:{ // SPI_SETWORKAREA
            if(!valid_buffer(out,16))return file_fail(c,b,87,4);
            std::array<u32,4> area{};
            for(unsigned i=0;i<4;++i)area[i]=cars_load32(b,out+4*i);
            if(area[0]>=area[2]||area[1]>=area[3]||area[2]>d.width||area[3]>d.height)
                return file_fail(c,b,87,4);
            d.work_area=area;return ret(c,b,1,4);
        }
        case 0x30:return transfer(d.work_area,false); // SPI_GETWORKAREA
        case 0x3a: // SPI_GETANIMATION, ANIMATIONINFO (two DWORDs)
            if(value!=8||!valid_buffer(out,8)||cars_load32(b,out)!=8)return file_fail(c,b,87,4);
            cars_store32(b,out+4,d.animation);return ret(c,b,1,4);
        case 0x3b:
            if(value!=8||!valid_buffer(out,8)||cars_load32(b,out)!=8)return file_fail(c,b,87,4);
            return set(d.animation,cars_load32(b,out+4)!=0);
        case 0x70:return get(d.mouse_speed);
        case 0x71:if(out<1||out>20)return file_fail(c,b,87,4);return set(d.mouse_speed,out);
        case 0x72:return get(0); // no screen saver process in the virtual desktop
        default:
            if(rt().trace)std::cerr<<"[SPI] unsupported action "<<action<<"\n";
            return file_fail(c,b,1439,4); // ERROR_INVALID_SPI_VALUE
    }
}
// Metrics of the same isolated logical display used by the diagnostic backend.
void GetSystemMetrics(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto index=arg(c,b,0);const auto& d=rt().desktop;
    u32 result=0;
    switch(index){
        case 0:case 16:case 78:result=d.width;break;
        case 1:case 17:case 79:result=d.height;break;
        case 43:result=3;break; // virtual mouse buttons
        case 80:result=1;break; // one logical monitor
        default:if(rt().trace)std::cerr<<"[METRICS] index "<<index<<" returns 0 (unmodeled)\n";break;
    }
    ret(c,b,result,1);
}
void GetClientRect(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto it=rt().window_rects.find(arg(c,b,0));const auto out=arg(c,b,1);
    if(it==rt().window_rects.end())return file_fail(c,b,1400,2);
    if(!valid_buffer(out,16))return file_fail(c,b,87,2);
    cars_store32(b,out,0);cars_store32(b,out+4,0);
    cars_store32(b,out+8,it->second[2]);cars_store32(b,out+12,it->second[3]);ret(c,b,1,2);
}
void ClientToScreen(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto it=rt().window_rects.find(arg(c,b,0));const auto out=arg(c,b,1);
    if(it==rt().window_rects.end())return file_fail(c,b,1400,2);
    if(!valid_buffer(out,8))return file_fail(c,b,87,2);
    cars_store32(b,out,cars_load32(b,out)+it->second[0]);cars_store32(b,out+4,cars_load32(b,out+4)+it->second[1]);ret(c,b,1,2);
}
// Only explicit guest quit messages are queued here; native input and
// WndProc dispatch require a real window/event backend.
void PostQuitMessage(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    rt().quit_message=arg(c,b,0);rt().quit_pending=true;ret(c,b,0,1);
}
void PeekMessageA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto out=arg(c,b,0),hwnd=arg(c,b,1),flags=arg(c,b,4);
    if(!valid_buffer(out,28))return file_fail(c,b,87,5);
    if(hwnd&&hwnd!=0xffffffffu&&!rt().hwnds.contains(hwnd))return file_fail(c,b,1400,5);
    if(rt().window)rt().window->pump();
    if(!rt().quit_pending)return ret(c,b,0,5);
    std::memset(b+out,0,28);cars_store32(b,out+4,0x12);
    cars_store32(b,out+8,rt().quit_message);
    const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-rt().boot_time).count();
    cars_store32(b,out+16,static_cast<u32>(ms));
    if(flags&1)rt().quit_pending=false;
    ret(c,b,1,5);
}

void InterlockedIncrement(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto old = cars_atomic_update(c, b, arg(c, b, 0), 4, [](u32 value) { return value + 1; });
    ret(c, b, old + 1, 1);
}
void InterlockedDecrement(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto old = cars_atomic_update(c, b, arg(c, b, 0), 4, [](u32 value) { return value - 1; });
    ret(c, b, old - 1, 1);
}
void InterlockedExchange(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle);
    const auto value = arg(c, b, 1);
    const auto old = cars_atomic_update(c, b, arg(c, b, 0), 4, [value](u32) { return value; });
    ret(c, b, old, 2);
}
#if defined(CARS_BINK_FFMPEG)
#include "hle_bink_ffmpeg.inc"
#else
// Bink is optional in this diagnostic build. Implement only the failure
// contract for opening movies/audio; do not fabricate a BINK structure or
// claim a decoder exists. Frame operations on nonexistent handles remain traps.
// The original game must handle BinkOpen returning nullptr for this to work.
void BinkSetSoundSystemUnavailable(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    std::cerr<<"[BINK] Cinematic audio backend unavailable; BinkSetSoundSystem returns failure\n";
    ret(c,b,0,2);
}
void BinkOpenDirectSoundUnavailable(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    ret(c,b,0,1);
}
void BinkOpenUnavailable(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    std::cerr<<"[BINK] Video decoder unavailable; BinkOpen returns NULL flags=0x"<<std::hex<<arg(c,b,1)<<std::dec<<"\n";
    ret(c,b,0,2);
}
void BinkCloseUnavailable(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    if(arg(c,b,0))throw std::runtime_error("BinkClose: no valid Bink handle exists");
    ret(c,b,0,1);
}
#endif
// The private VM arena uses host-page granularity (16 KiB on some Android
// devices). Unsupported protection modifiers and external fixed ranges fail.
bool vm_protection(u32 p){return p==1||p==2||p==4||p==0x10||p==0x20||p==0x40;}
auto vm_find(u32 start,u32 size){
    auto it=rt().vm_allocations.upper_bound(start);
    if(it==rt().vm_allocations.begin())return rt().vm_allocations.end();
    --it;
    return std::uint64_t(start)+size<=std::uint64_t(it->first)+it->second.size?it:rt().vm_allocations.end();
}
void VirtualAlloc(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const u32 requested=arg(c,b,0),bytes=arg(c,b,1),type=arg(c,b,2),protect=arg(c,b,3),page=rt().vm_page_size;
    if(!bytes||!vm_protection(protect)||!rt().vm_apply||(type!=0x1000&&type!=0x2000&&type!=0x3000))
        return file_fail(c,b,87,4);
    const bool reserve=(type&0x2000)||!requested;
    u32 start=requested?(requested&~(reserve?65535u:page-1)):Runtime::vm_begin;
    auto length=(std::uint64_t(bytes)+(requested?requested-start:0)+page-1)&~std::uint64_t(page-1);
    if(length>Runtime::vm_end-Runtime::vm_begin)return file_fail(c,b,8,4);
    const u32 size=static_cast<u32>(length);
    auto& map=rt().vm_allocations;
    if(reserve&&!requested){
        for(const auto& [lo,region]:map){
            if(std::uint64_t(start)+size<=lo)break;
            start=static_cast<u32>((std::uint64_t(lo)+region.size+65535)&~65535ull);
        }
    }
    if(start<Runtime::vm_begin||std::uint64_t(start)+size>Runtime::vm_end)return file_fail(c,b,487,4);
    auto it=map.end();
    if(reserve){
        auto next=map.lower_bound(start);
        if((next!=map.end()&&std::uint64_t(start)+size>next->first)||
           (next!=map.begin()&&std::uint64_t(std::prev(next)->first)+std::prev(next)->second.size>start))
            return file_fail(c,b,487,4);
        it=map.emplace(start,Runtime::VmAllocation{size,protect,{}}).first;
    }else{
        it=vm_find(start,size);if(it==map.end()||rt().file_views.contains(it->first))return file_fail(c,b,487,4);
    }
    if(type&0x1000){
        // Recommit preserves existing pages and their protection.
        for(u32 p=start;p<start+size;p+=page){
            if(it->second.pages.contains(p))continue;
            if(!rt().vm_apply(p,page,protect)){
                if(reserve){rt().vm_mark(start,size,false);rt().vm_apply(start,size,0);map.erase(it);}
                return file_fail(c,b,8,4);
            }
            it->second.pages.emplace(p,protect);
            rt().vm_mark(p,page,protect!=1);
        }
    }
    ret(c,b,start,4);
}
void VirtualFree(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const u32 address=arg(c,b,0),bytes=arg(c,b,1),type=arg(c,b,2),page=rt().vm_page_size;
    auto& map=rt().vm_allocations;
    if(!rt().vm_apply||!address)return file_fail(c,b,87,3);
    if(type==0x8000){
        auto it=map.find(address);
        if(bytes||it==map.end()||rt().file_views.contains(address))return file_fail(c,b,487,3);
        if(!rt().vm_apply(address,it->second.size,0))return file_fail(c,b,8,3);
        rt().vm_mark(address,it->second.size,false);
        map.erase(it);return ret(c,b,1,3);
    }
    if(type!=0x4000)return file_fail(c,b,87,3);
    const auto start=address&~(page-1);
    auto length=(std::uint64_t(bytes)+address-start+page-1)&~std::uint64_t(page-1);
    auto it=vm_find(start,1);
    if(it==map.end()||rt().file_views.contains(it->first))return file_fail(c,b,487,3);
    if(!bytes){if(address!=it->first)return file_fail(c,b,87,3);length=it->second.size;}
    if(length>0xffffffffu||vm_find(start,static_cast<u32>(length))!=it)return file_fail(c,b,487,3);
    const auto size=static_cast<u32>(length);
    if(!rt().vm_apply(start,size,0))return file_fail(c,b,8,3);
    rt().vm_mark(start,size,false);
    for(u32 p=start;p<start+size;p+=page)it->second.pages.erase(p);
    ret(c,b,1,3);
}
void VirtualProtect(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const u32 address=arg(c,b,0),bytes=arg(c,b,1),protect=arg(c,b,2),old=arg(c,b,3),page=rt().vm_page_size;
    const auto start=address&~(page-1);
    const auto length=(std::uint64_t(bytes)+address-start+page-1)&~std::uint64_t(page-1);
    if(!bytes||!valid_buffer(old,4)||!vm_protection(protect)||!rt().vm_apply||length>0xffffffffu)return file_fail(c,b,87,4);
    const auto size=static_cast<u32>(length);auto it=vm_find(start,size);
    if(it==rt().vm_allocations.end())return file_fail(c,b,487,4);
    if(rt().file_views.contains(it->first)&&protect!=1&&protect!=2)return file_fail(c,b,87,4);
    for(u32 p=start;p<start+size;p+=page)if(!it->second.pages.contains(p))return file_fail(c,b,487,4);
    const auto previous=it->second.pages.at(start);
    // Write the output while the caller's buffer is still writable.
    cars_store32(b,old,previous);
    if(!rt().vm_apply(start,size,protect))return file_fail(c,b,87,4);
    rt().vm_mark(start,size,protect!=1);
    for(u32 p=start;p<start+size;p+=page)it->second.pages.at(p)=protect;
    ret(c,b,1,4);
}
void VirtualQuery(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const u32 address=arg(c,b,0),out=arg(c,b,1),len=arg(c,b,2),page=rt().vm_page_size;
    if(len<28||!valid_buffer(out,28)||address>=guest_max_address)return file_fail(c,b,87,3);
    const u32 start=address&~(page-1);u32 end=0,allocation=0,initial=0,state=0x10000,protect=0,type=0;
    auto it=vm_find(start,1);
    if(it!=rt().vm_allocations.end()){
        allocation=it->first;initial=it->second.initial_protection;type=rt().file_views.contains(allocation)?0x40000u:0x20000u;
        auto protection=[&](u32 p){auto pg=it->second.pages.find(p);return pg==it->second.pages.end()?0u:pg->second;};
        protect=protection(start);state=protect?0x1000:0x2000;end=start+page;
        while(end<allocation+it->second.size&&protection(end)==protect)end+=page;
    }else if(start>=Runtime::vm_begin&&start<Runtime::vm_end){
        auto next=rt().vm_allocations.lower_bound(start);
        end=next==rt().vm_allocations.end()?Runtime::vm_end:next->first;
    }else if(start>=rt().image_base&&std::uint64_t(start)<std::uint64_t(rt().image_base)+rt().image_size){
        allocation=rt().image_base;initial=protect=0x40;state=0x1000;type=0x1000000;
        end=static_cast<u32>((std::uint64_t(allocation)+rt().image_size+page-1)&~std::uint64_t(page-1));
    }else if(valid_buffer(start,page)){
        allocation=start;initial=protect=4;state=0x1000;type=0x20000;end=start+page;
    }else return file_fail(c,b,487,3);
    const u32 fields[]={start,allocation,initial,end-start,state,protect,type};
    for(unsigned i=0;i<7;++i)cars_store32(b,out+i*4,fields[i]);
    ret(c,b,28,3);
}
void DeleteFileA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto address=arg(c,b,0);std::string name;
    if(!address||!registry_string(b,address,name)||name.empty())return file_fail(c,b,87,1);
    const auto path=resolve_guest_path(file_name(b,address,false));
    if(path.empty()||path==rt().game_root)return file_fail(c,b,2,1);
    struct stat st{};
    if(lstat(path.c_str(),&st)!=0)return file_fail(c,b,file_error(errno),1);
    if(!S_ISREG(st.st_mode))return file_fail(c,b,5,1);
    if(unlink(path.c_str())!=0)return file_fail(c,b,file_error(errno),1);
    ret(c,b,1,1);
}
void IsProcessorFeaturePresent(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    // Match the conservative guest CPUID profile (TSC, CMOV); do not advertise
    // host ARM instructions or unvalidated guest SIMD capabilities.
    const auto feature=arg(c,b,0);
    ret(c,b,(feature==3||feature==8)?1u:0u,1);
}
// Enumerate the actual locale profile implemented by the guest runtime.
void EnumSystemLocalesA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto callback=arg(c,b,0),flags=arg(c,b,1);
    if(!callback||(flags!=1&&flags!=2)||!rt().guest_callback||!valid_buffer(callback,1))
        return file_fail(c,b,87,2);
    if(c.esp<16||!valid_buffer(c.esp-16,16))return file_fail(c,b,87,2);
    auto nested=c;nested.esp-=16;
    std::memcpy(b+nested.esp,"00000409",9);
    const std::array<u32,1> args{nested.esp};
    rt().guest_callback(nested,callback,args);
    return ret(c,b,1,2);
}
void GetVolumeInformationA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto root=arg(c,b,0),label=arg(c,b,1),labelcap=arg(c,b,2),serial=arg(c,b,3),
        maxname=arg(c,b,4),features=arg(c,b,5),fsname=arg(c,b,6),fscap=arg(c,b,7);
    std::string name;
    if(!registry_string(b,root,name))return file_fail(c,b,87,8);
    std::replace(name.begin(),name.end(),'/','\\');
    if(root&&lower(name)!="c:\\")return file_fail(c,b,15,8);
    constexpr char volume[]="Cars",fs[]="CARSFS";
    if((label&&(labelcap<sizeof(volume)||!valid_buffer(label,sizeof(volume))))||
       (fsname&&(fscap<sizeof(fs)||!valid_buffer(fsname,sizeof(fs))))||
       (serial&&!valid_buffer(serial,4))||(maxname&&!valid_buffer(maxname,4))||
       (features&&!valid_buffer(features,4)))return file_fail(c,b,87,8);
    struct statvfs info{};
    if(statvfs(rt().game_root.c_str(),&info)!=0)return file_fail(c,b,file_error(errno),8);
    if(label)std::memcpy(b+label,volume,sizeof(volume));
    if(fsname)std::memcpy(b+fsname,fs,sizeof(fs));
    // Stable identity of the isolated virtual filesystem, not the host disk.
    if(serial)cars_store32(b,serial,0x43415253);
    if(maxname)cars_store32(b,maxname,static_cast<u32>(std::min<unsigned long>(info.f_namemax,255)));
    if(features)cars_store32(b,features,2u); // case-preserved names
    ret(c,b,1,8);
}
void AdjustWindowRectEx(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto rect=arg(c,b,0),style=arg(c,b,1),menu=arg(c,b,2),ex=arg(c,b,3);
    if(!valid_buffer(rect,16))return file_fail(c,b,87,4);
    // The Android surface is borderless; no host decorations or menus exist.
    // Reject requested non-client decorations instead of inventing geometry.
    if(menu||(style&0x00c40000u)||(ex&0x00000300u))return file_fail(c,b,120,4);
    ret(c,b,1,4);
}
void ChangeDisplaySettingsA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto p=arg(c,b,0),flags=arg(c,b,1);
    if(flags&~6u)return ret(c,b,0xfffffffeu,2);
    if(!p){
        if(!(flags&2u)){rt().desktop.width=640;rt().desktop.height=480;rt().desktop.work_area={0,0,640,480};}
        return ret(c,b,0,2);
    }
    if(!valid_buffer(p,156)||cars_load_n(b,p+36,2)<156)return ret(c,b,0xfffffffbu,2);
    const auto fields=cars_load32(b,p+40);
    if(fields&~0x005c0000u)return ret(c,b,0xfffffffbu,2);
    const auto width=(fields&0x80000u)?cars_load32(b,p+108):rt().desktop.width;
    const auto height=(fields&0x100000u)?cars_load32(b,p+112):rt().desktop.height;
    const auto bits=(fields&0x40000u)?cars_load32(b,p+104):32;
    const auto freq=(fields&0x400000u)?cars_load32(b,p+120):60;
    if(width<320||height<200||width>4096||height>4096||(bits!=16&&bits!=32)||freq>240)
        return ret(c,b,0xfffffffeu,2);
    if(!(flags&2u)){rt().desktop.width=width;rt().desktop.height=height;rt().desktop.work_area={0,0,width,height};}
    ret(c,b,0,2);
}
// Windows wsprintf is cdecl, has a 1024-character output limit and does
// not support floating-point conversions. Format guest arguments explicitly;
// never use guest text as a host printf format or dereference guest pointers.
void wsprintf_impl(X86Context& c,std::uint8_t* b,bool wide){
    const auto dest=arg(c,b,0),fmt=arg(c,b,1);
    const unsigned stride=wide?2:1;
    auto fail_format=[&]{file_fail(c,b,87,0,0xffffffffu);};
    if(!valid_buffer(fmt,stride)||!dest){fail_format();return;}
    std::u16string format,result;
    auto read_string=[&](u32 ptr,bool w,std::u16string& out,unsigned limit,bool terminate){
        const unsigned step=w?2:1;
        if(!ptr){out=u"(null)";return true;}
        for(unsigned i=0;i<limit;++i){
            const auto pos=std::uint64_t(ptr)+std::uint64_t(i)*step;
            if(pos+step>0x100000000ull||!valid_buffer(static_cast<u32>(pos),step))return false;
            const auto ch=w?cars_load_n(b,static_cast<u32>(pos),2):ansi_to_utf16(b[pos]);
            if(!ch)return true;
            out.push_back(static_cast<char16_t>(ch));
        }
        return !terminate;
    };
    if(!read_string(fmt,wide,format,1024,true)){fail_format();return;}
    unsigned index=2;
    auto take=[&](u32& value){
        const auto pos=std::uint64_t(c.esp)+4+4*index++;
        if(pos+4>0x100000000ull||!valid_buffer(static_cast<u32>(pos),4))return false;
        value=cars_load32(b,static_cast<u32>(pos));return true;
    };
    for(std::size_t i=0;i<format.size();++i){
        if(format[i]!=u'%'){result+=format[i];continue;}
        if(++i==format.size()){fail_format();return;}
        if(format[i]==u'%'){result+=u'%';continue;}
        bool left=false,zero=false,alternate=false,plus=false,space=false;
        for(;i<format.size();++i){
            if(format[i]==u'-')left=true;
            else if(format[i]==u'0')zero=true;
            else if(format[i]==u'#')alternate=true;
            else if(format[i]==u'+')plus=true;
            else if(format[i]==u' ')space=true;
            else break;
        }
        unsigned width=0,precision=1023;bool has_precision=false;
        while(i<format.size()&&format[i]>=u'0'&&format[i]<=u'9'){
            width=width*10+unsigned(format[i++]-u'0');if(width>1023){fail_format();return;}
        }
        if(i<format.size()&&format[i]==u'.'){
            ++i;has_precision=true;precision=0;
            while(i<format.size()&&format[i]>=u'0'&&format[i]<=u'9'){
                precision=precision*10+unsigned(format[i++]-u'0');if(precision>1023){fail_format();return;}
            }
        }
        char16_t size=0;
        if(i<format.size()&&(format[i]==u'h'||format[i]==u'l'||format[i]==u'w'))size=format[i++];
        if(i==format.size()){fail_format();return;}
        const auto spec=format[i];u32 value{};
        if(!take(value)){fail_format();return;}
        std::u16string field,prefix;
        if(spec==u's'||spec==u'S'){
            const bool w=size==u'h'?false:size==u'l'||size==u'w'?true:spec==u's'?wide:!wide;
            if(!read_string(value,w,field,has_precision?precision:1024,!has_precision)){fail_format();return;}
            if(has_precision&&field.size()>precision)field.resize(precision);
            zero=false;
        }else if(spec==u'c'||spec==u'C'){
            const bool w=size==u'h'?false:size==u'l'||size==u'w'?true:spec==u'c'?wide:!wide;
            field+=static_cast<char16_t>(w?value&0xffffu:ansi_to_utf16(static_cast<std::uint8_t>(value)));
            zero=false;
        }else if(spec==u'd'||spec==u'i'||spec==u'u'||spec==u'x'||spec==u'X'||spec==u'p'){
            const bool signed_value=spec==u'd'||spec==u'i';
            if(size==u'h')value=signed_value?static_cast<u32>(static_cast<std::int16_t>(value)):value&0xffffu;
            if(signed_value){
                if(value&0x80000000u){prefix=u"-";value=0u-value;}
                else if(plus)prefix=u"+";else if(space)prefix=u" ";
            }
            const unsigned radix=(spec==u'x'||spec==u'X'||spec==u'p')?16:10;
            const auto digits=(spec==u'X'||spec==u'p')?u"0123456789ABCDEF":u"0123456789abcdef";
            const bool nonzero=value!=0;
            if(value||!has_precision||precision)do{field+=digits[value%radix];value/=radix;}while(value);
            std::reverse(field.begin(),field.end());
            if(spec==u'p'){has_precision=true;precision=8;}
            if(has_precision&&field.size()<precision)field.insert(0,precision-field.size(),u'0');
            if(alternate&&nonzero&&radix==16)prefix+=spec==u'X'?u"0X":u"0x";
        }else{fail_format();return;}
        if(prefix.size()+field.size()<width){
            const auto pad=width-prefix.size()-field.size();
            if(left)field.append(pad,u' ');
            else if(zero&&!has_precision)field.insert(0,pad,u'0');
            else prefix.insert(0,pad,u' ');
        }
        if(result.size()+prefix.size()+field.size()>1023){fail_format();return;}
        result+=prefix;result+=field;
    }
    if(result.size()>1023||!valid_buffer(dest,(result.size()+1)*stride)){fail_format();return;}
    for(std::size_t i=0;i<result.size();++i){
        if(wide)cars_store_n(b,dest+2*i,result[i],2);
        else{
            unsigned ch=0;
            while(ch<256&&ansi_to_utf16(static_cast<std::uint8_t>(ch))!=result[i])++ch;
            b[dest+i]=ch<256?static_cast<std::uint8_t>(ch):'?';
        }
    }
    cars_store_n(b,dest+result.size()*stride,0,stride);
    ret(c,b,static_cast<u32>(result.size()),0);
}
void wsprintfA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);wsprintf_impl(c,b,false);}
void wsprintfW(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);wsprintf_impl(c,b,true);}
// FileEx completes the bounded host I/O synchronously, but defers the
// Win32 completion routine to an alertable wait on the initiating thread.
// No host callback ever receives a guest function pointer.
void file_ex(X86Context& c,std::uint8_t* b,bool write_op){
    const auto handle=arg(c,b,0),data=arg(c,b,1),size=arg(c,b,2),ov=arg(c,b,3),cb=arg(c,b,4);
    const auto fd=guest_fd(handle);
    if(fd<0)return file_fail(c,b,6,5);
    if(!rt().overlapped_handles.contains(handle)||!valid_buffer(data,size)||size>0x7fffffffu||
       !valid_buffer(ov,20)||!valid_buffer(cb,1)||!rt().guest_callback)return file_fail(c,b,87,5);
    auto& queue=rt().io_completions[sync_tid(c,b)];
    if(queue.size()>=4096)return file_fail(c,b,8,5);
    for(const auto& [tid,items]:rt().io_completions)for(const auto& item:items)
        if(item.overlap==ov)return file_fail(c,b,87,5);
    const auto offset=std::uint64_t(cars_load32(b,ov+8))|(std::uint64_t(cars_load32(b,ov+12))<<32);
    if(offset>std::uint64_t(std::numeric_limits<off_t>::max())-size)return file_fail(c,b,87,5);
    ssize_t count;
    do{count=write_op?pwrite(fd,b+data,size,static_cast<off_t>(offset)):pread(fd,b+data,size,static_cast<off_t>(offset));}while(count<0&&errno==EINTR);
    const u32 error=count<0?file_error(errno):(!write_op&&size&&!count?38u:0u);
    const u32 bytes=count<0?0u:static_cast<u32>(count);
    if(!write_op&&bytes&&rt().window)rt().window->file_read(bytes);
    cars_store32(b,ov,error?0xc0000001u:0u);cars_store32(b,ov+4,bytes);
    rt().io_results[ov]={handle,error,bytes};
    queue.push_back({handle,ov,cb,error,bytes});
    ret(c,b,1,5);
}
void ReadFileEx(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);file_ex(c,b,false);}
void WriteFileEx(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);file_ex(c,b,true);}
void GetOverlappedResult(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto handle=arg(c,b,0),ov=arg(c,b,1),done=arg(c,b,2);
    if(guest_fd(handle)<0)return file_fail(c,b,6,4);
    if(!valid_buffer(ov,20)||!valid_buffer(done,4))return file_fail(c,b,87,4);
    const auto it=rt().io_results.find(ov);
    if(it==rt().io_results.end()||it->second.handle!=handle)return file_fail(c,b,87,4);
    cars_store32(b,done,it->second.bytes);
    if(it->second.error)return file_fail(c,b,it->second.error,4);
    ret(c,b,1,4);
}
void SleepEx(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto ms=arg(c,b,0);const bool alert=arg(c,b,1)!=0;
    const auto tid=sync_tid(c,b);
    auto it=rt().io_completions.find(tid);
    if(alert&&it!=rt().io_completions.end()&&!it->second.empty()){
        auto pending=std::move(it->second);rt().io_completions.erase(it);
        for(const auto& item:pending){
            const std::array<u32,3> args{item.error,item.bytes,item.overlap};
            rt().guest_callback(c,item.callback,args);
        }
        return ret(c,b,0xc0,2); // WAIT_IO_COMPLETION
    }
    if(ms==0xffffffffu)throw std::runtime_error("SleepEx: infinite alertable wait without a pending completion");
    ret(c,b,0,2);
    if(rt().sleep_thread)rt().sleep_thread(c,ms);
    else if(ms)std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}
// Read-only, file-backed sections. No writable shared sections, pagefile
// mappings, named objects, executable mappings or copy-on-write views yet.
void CreateFileMappingA(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto h=arg(c,b,0),protect=arg(c,b,2);
    auto f=rt().file_handles.find(h);
    if(f==rt().file_handles.end())return file_fail(c,b,6,6);
    if(arg(c,b,1)||arg(c,b,5)||protect!=2)return file_fail(c,b,87,6);
    struct stat st{};
    if(fstat(*f->second,&st)!=0||!S_ISREG(st.st_mode)||st.st_size<=0)return file_fail(c,b,1006,6);
    auto size=(std::uint64_t(arg(c,b,3))<<32)|arg(c,b,4);
    if(!size)size=static_cast<std::uint64_t>(st.st_size);
    if(size>static_cast<std::uint64_t>(st.st_size))return file_fail(c,b,5,6);
    const auto id=rt().next_mapping_handle++;
    rt().mapping_handles.emplace(id,Runtime::FileMapping{f->second,size});
    ret(c,b,id,6);
}
void MapViewOfFile(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto h=arg(c,b,0),access=arg(c,b,1),requested=arg(c,b,4),page=rt().vm_page_size;
    auto it=rt().mapping_handles.find(h);
    if(it==rt().mapping_handles.end())return file_fail(c,b,6,5);
    if(access!=4||!rt().vm_map_file||!rt().vm_unmap_file)return file_fail(c,b,87,5);
    const auto offset=(std::uint64_t(arg(c,b,2))<<32)|arg(c,b,3);
    if(offset%65536||offset>=it->second.size)return file_fail(c,b,1132,5);
    const auto available=it->second.size-offset;
    const auto size=requested?std::uint64_t(requested):available;
    if(!size||size>available||size>Runtime::vm_end-Runtime::vm_begin)return file_fail(c,b,8,5);
    const auto rounded=static_cast<u32>((size+page-1)&~std::uint64_t(page-1));
    u32 addr=Runtime::vm_begin;
    for(const auto& [lo,r]:rt().vm_allocations){
        if(std::uint64_t(addr)+rounded<=lo)break;
        addr=static_cast<u32>((std::uint64_t(lo)+r.size+65535)&~65535ull);
    }
    if(std::uint64_t(addr)+rounded>Runtime::vm_end)return file_fail(c,b,8,5);
    Runtime::VmAllocation region{rounded,2,{}};
    for(u32 p=addr;p<addr+rounded;p+=page)region.pages.emplace(p,2);
    if(!rt().vm_map_file(addr,rounded,*it->second.file,offset))return file_fail(c,b,5,5);
    try{rt().vm_allocations.emplace(addr,std::move(region));rt().file_views.insert(addr);}
    catch(...){rt().vm_unmap_file(addr,rounded);rt().vm_allocations.erase(addr);throw;}
    rt().vm_mark(addr,rounded,true);
    ret(c,b,addr,5);
}
void UnmapViewOfFile(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto addr=arg(c,b,0);
    if(!rt().file_views.contains(addr)||!rt().vm_unmap_file)return file_fail(c,b,487,1);
    auto it=rt().vm_allocations.find(addr);
    if(it==rt().vm_allocations.end()||!rt().vm_unmap_file(addr,it->second.size))return file_fail(c,b,487,1);
    rt().vm_mark(addr,it->second.size,false);
    rt().vm_allocations.erase(it);rt().file_views.erase(addr);ret(c,b,1,1);
}
// x86 global unwind for the ordinary registration-chain case. The handler
// is a guest cdecl routine, not a host function pointer. Collided/nested
// unwind and full second-chance exception delivery remain unsupported.
void RtlUnwind(X86Context& c,std::uint8_t* b){ cars::perf::Scope timing89(cars::perf::Hle);
    const auto target=arg(c,b,0),record=arg(c,b,2),value=arg(c,b,3);
    const auto teb=cars_fs_base(c),return_ip=cars_load32(b,c.esp);
    auto fault=[&](u32 code){throw CarsGuestFault(c.eip_atual,code);};
    CarsGuestFault unwind(return_ip,0xc0000027u);
    unwind.flags=target?2u:6u;
    auto snap=snapshot_seh(rt(),c,unwind);
    if(!snap.valid_chain)fault(0xc0000028u);
    if(target&&target!=0xffffffffu&&std::none_of(snap.chain.begin(),snap.chain.end(),[&](const auto& entry){return entry.first==target;}))
        fault(0xc0000029u);
    if(record&&!valid_buffer(record,80))fault(0xc0000005u);
    // A local Win32 wire record, CONTEXT, dispatcher record, and callback
    // stack must stay below the current ESP within the guest thread stack.
    if(c.esp<832||!valid_buffer(c.esp-832,832)||c.esp-832<cars_load32(b,teb+8))fault(0xc0000028u);
    const auto scratch=c.esp-816,context=scratch+80,dispatch=context+716;
    const auto exception=record?record:scratch;
    if(!record)std::memcpy(b+exception,snap.record.data(),80);
    cars_store32(b,exception+4,cars_load32(b,exception+4)|unwind.flags);
    cars_store32(snap.context.data(),176,value);
    cars_store32(snap.context.data(),184,return_ip);
    cars_store32(snap.context.data(),196,c.esp+20);
    std::memcpy(b+context,snap.context.data(),716);
    for(const auto& [frame,handler]:snap.chain){
        if(frame==target)return ret(c,b,value,4);
        if(!rt().guest_callback_cdecl)throw std::runtime_error("RtlUnwind: cdecl exception callback unavailable");
        if(cars_load32(b,teb)!=frame)fault(0xc0000028u);
        const auto next=cars_load32(b,frame);
        cars_store32(b,dispatch,0);
        auto nested=c;nested.esp=scratch;
        const std::array<u32,4> args{exception,frame,context,dispatch};
        const auto disposition=rt().guest_callback_cdecl(nested,handler,args);
        if(disposition!=1)throw std::runtime_error("RtlUnwind: unsupported exception disposition "+std::to_string(disposition));
        cars_store32(b,teb,next);
    }
    if(target==0xffffffffu)return ret(c,b,value,4);
    throw unwind;
}
void ExitProcess(X86Context& c, std::uint8_t* b) { cars::perf::Scope timing89(cars::perf::Hle); throw GuestExit{static_cast<int>(arg(c, b, 0))}; }
}  // namespace
// Fast path for a verified CRT lookup preserving the thread's last error.
// Resolve all three function pointers by identity on each call. Initialization,
// substituted imports, tracing and null slots stay on the ordinary path.
bool cached_tls_value(X86Context& c,std::uint8_t* b,u32 getter,u32 reader,
                      u32 setter,u32 key,u32 after_restore){
    auto& r=rt();
    if(!r.aot_cooperative||r.trace||r.verify||r.measure_thunks||r.missing_collector||
       c.observe_icall||c.observe_edge||c.observe_thunk||c.observe_return||
       c.esp<16||!c.fs_base||!r.mapped||!r.mapped(c.esp-16,20)||
       !r.mapped(c.fs_base,teb_tls_slots+r.tls_slots.size()*4))return false;
    const auto aliases_stack=[&](u32 p,std::size_t n){
        return p<c.esp&&std::uint64_t(p)+n>c.esp-16;
    };
    if(aliases_stack(c.fs_base,teb_tls_slots+r.tls_slots.size()*4)||
       aliases_stack(getter,4)||aliases_stack(reader,4)||
       aliases_stack(setter,4)||aliases_stack(key,4))return false;
    if(cars_lookup(c,cars_load32(b,getter))!=GetLastError||
       cars_lookup(c,cars_load32(b,reader))!=TlsGetValue||
       cars_lookup(c,cars_load32(b,setter))!=SetLastError)return false;
    const auto slot=cars_load32(b,key);
    if(slot>=r.tls_slots.size()||!r.tls_slots.test(slot))return false;
    const auto result=cars_load32(b,c.fs_base+teb_tls_slots+4*slot);
    if(!result)return false;
    const auto error=cars_load32(b,c.fs_base+0x34);
    // Preserve the scratch words visible below ESP after the stdcall returns.
    cars_store32(b,c.esp-4,c.ebx);
    cars_store32(b,c.esp-8,c.esi);
    cars_store32(b,c.esp-12,error);
    cars_store32(b,c.esp-16,after_restore);
    c.eax=result;
    cars_logic(c,result);
    return true;
}
void init_win32(ImportTable& t) {
#define CARS_IMPORT(dll, function, argc, convention, handler) \
    t[lower(dll "!" #function)] = &handler;
#include "imports.def"
#undef CARS_IMPORT
    // dsound.dll exports DirectSoundCreate8 at ordinal 11.
    t["dsound.dll!#11"] = &DirectSoundCreate8;
#if defined(CARS_BINK_FFMPEG)
    t["binkw32.dll!_binksetsoundsystem@8"]=&BinkSetSoundSystemNative;
    t["binkw32.dll!_binkopendirectsound@4"]=&BinkOpenDirectSoundNative;
    t["binkw32.dll!_binkopen@8"]=&BinkOpenNative;
    t["binkw32.dll!_binkclose@4"]=&BinkCloseNative;
    t["binkw32.dll!_binkdoframe@4"]=&BinkDoFrameNative;
    t["binkw32.dll!_binknextframe@4"]=&BinkNextFrameNative;
    t["binkw32.dll!_binkwait@4"]=&BinkWaitNative;
    t["binkw32.dll!_binkgoto@12"]=&BinkGotoNative;
    t["binkw32.dll!_binkcopytobuffer@28"]=&BinkCopyToBufferNative;
    t["binkw32.dll!_binksetvolume@12"]=&BinkSetVolumeNative;
#else
    t["binkw32.dll!_binksetsoundsystem@8"]=&BinkSetSoundSystemUnavailable;
    t["binkw32.dll!_binkopendirectsound@4"]=&BinkOpenDirectSoundUnavailable;
    t["binkw32.dll!_binkopen@8"]=&BinkOpenUnavailable;
    t["binkw32.dll!_binkclose@4"]=&BinkCloseUnavailable;
#endif
}
}  // namespace cars::hle
