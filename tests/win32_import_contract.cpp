#include "hle.hpp"
#include "seh.hpp"
#include "import_abi.hpp"
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <sys/stat.h>
#include <fstream>
#include <unistd.h>

namespace cars::hle {
Runtime* g_rt;
u32 alloc_thunk(Runtime& r, X86Handler h) {
    const auto id = r.thunk;
    r.thunk += 16;
    cars_register(*r.table, id, h);
    return id;
}
std::string lower(std::string text) {
    for (auto& c : text) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return text;
}
}

struct WindowTest : cars::hle::WindowBackend {
    void* create(const char*, int, int, int, int) override { return this; }
    void destroy(void*) override {}
    void pump() override {}
};

int main() {
    using namespace cars::hle;
    alignas(4) std::array<std::uint8_t, 0x12000> memory{};
    auto* b = memory.data();
    X86Dispatch dispatch;
    Runtime runtime;
    runtime.base=b;runtime.mapped=[&](u32 addr,std::size_t n){return std::uint64_t(addr)+n<=memory.size();};
    WindowTest window;
    runtime.heap_arena_begin = 0x2000;
    runtime.heap_arena_end = 0xa000;
    runtime.window = &window;
    runtime.table = &dispatch;
    runtime.game_root = std::filesystem::canonical(std::filesystem::current_path());
    runtime.image_base = 0x400000;
    runtime.image_name = "C:\\Cars.exe";
    runtime.command_line = 512;
    runtime.modules.emplace(0x7d000000, Runtime::Module{"kernel32.dll", 1});
    g_rt = &runtime;
    init_win32(runtime.exports);
    X86Context ctx{};
    ctx.dispatch = &dispatch;
    ctx.fs_base = 256;
    const auto run = [&](const char* name, unsigned argc) {
        ctx.esp = 64;
        ctx.ebx = 0x01020304;
        ctx.esi = 0x05060708;
        ctx.edi = 0x090a0b0c;
        ctx.ebp = 0x0d0e0f10;
        cars_store32(b, 64, 0x12345678);
        for(unsigned i = 0; i < argc; ++i) cars_store32(b, 68 + 4 * i, 0);
        const auto clear = [&] {
            assert(ctx.ebx == 0x01020304 && ctx.esi == 0x05060708);
            assert(ctx.edi == 0x090a0b0c && ctx.ebp == 0x0d0e0f10);
        };
        const auto set = [&](unsigned i, u32 value) { cars_store32(b, 68 + 4 * i, value); };
        const std::string key = lower(name);
        u32 expected = 0;
        if(key.ends_with("!wsprintfa")||key.ends_with("!wsprintfw")){
            const bool wide=key.ends_with("!wsprintfw");
            const char fmt[]="%04X %d %s";
            const char str[]="Cars";
            if(wide){
                for(unsigned i=0;i<sizeof(fmt);++i)cars_store_n(b,0x11000+2*i,fmt[i],2);
                for(unsigned i=0;i<sizeof(str);++i)cars_store_n(b,0x11040+2*i,str[i],2);
            }else{
                std::memcpy(b+0x11000,fmt,sizeof(fmt));std::memcpy(b+0x11040,str,sizeof(str));
            }
            set(0,0x11100);set(1,0x11000);set(2,0x2a);set(3,0xfffffff9u);set(4,0x11040);
            runtime.exports.at(key)(ctx,b);
            constexpr char expected_text[]="002A -7 Cars";
            assert(ctx.eax==sizeof(expected_text)-1&&ctx.esp==68&&ctx.eip_atual==0x12345678);
            for(unsigned i=0;i<sizeof(expected_text);++i)assert(cars_load_n(b,0x11100+i*(wide?2:1),wide?2:1)==static_cast<unsigned char>(expected_text[i]));
            clear();return;
        }else if(key.ends_with("!rtlunwind")){
            bool caught=false;try{runtime.exports.at(key)(ctx,b);}catch(const CarsGuestFault&){caught=true;}
            assert(caught);clear();return;
        }else if(key.ends_with("!exitthread")){
            bool caught=false;try{runtime.exports.at(key)(ctx,b);}catch(const std::runtime_error&){caught=true;}assert(caught);return;
        }else if(key.ends_with("!resumethread")||key.ends_with("!suspendthread")){expected=0xffffffffu;
        }else if(key.ends_with("!createthread")||key.ends_with("!getexitcodethread")||key.ends_with("!setthreadpriority")){expected=0;
        }else if(key.ends_with("!findfirstfilea")||key.ends_with("!createfilea")||key.ends_with("!createfilew")||key.ends_with("!getfilesize")||key.ends_with("!setfilepointer")) {
            expected=0xffffffffu;
        } else if(key.ends_with("!closehandle")||key.ends_with("!findclose")||key.ends_with("!findnextfilea")||key.ends_with("!readfile")||key.ends_with("!writefile")||key.ends_with("!flushfilebuffers")||key.ends_with("!setendoffile")||key.ends_with("!getfullpathnamea")) {
            expected=0;
        } else if(key.ends_with("!filetimetolocalfiletime")||key.ends_with("!filetimetosystemtime")) {
            expected=0; // null buffers rejected; valid dates tested below
        } else if(key.ends_with("!gettimezoneinformation")) {
            expected=0xffffffffu; // null pointer
        } else if(key.find("advapi32.dll!reg")==0) {
            expected=6; // invalid key handle
        } else if(key.ends_with("!createmutexa")||key.ends_with("!createeventa")) {
            expected=runtime.next_sync_handle;
        } else if(key.ends_with("!waitforsingleobject")||key.ends_with("!waitformultipleobjects")) {
            expected=0xffffffffu;
        } else if(key.ends_with("!releasemutex")||key.ends_with("!setevent")||key.ends_with("!resetevent")) {
            expected=0;
        } else if(key.ends_with("!getlogicaldrives")) {
            expected=4;
        } else if(key.ends_with("!getdrivetypea")) {
            expected=3;
        } else if(key.ends_with("!getdiskfreespaceexa")) {
            expected=1;
        } else if(key.ends_with("!unmapviewoffile")||key.ends_with("!createfilemappinga")||key.ends_with("!mapviewoffile")) {
            expected=0;
        } else if(key.ends_with("!readfileex")||key.ends_with("!writefileex")||key.ends_with("!getoverlappedresult")||key.ends_with("!sleepex")) {
            expected=0;
        } else if(key.ends_with("!enumsystemlocalesa")||key.ends_with("!registerclassexw")||key.ends_with("!createwindowexw")||key.ends_with("!adjustwindowrectex")||key.ends_with("!changedisplaysettingsa")) {
            expected=0;
        } else if(key.ends_with("!getvolumeinformationa")) {
            expected=1;
        } else if(key.ends_with("!virtualalloc")||key.ends_with("!virtualfree")||key.ends_with("!virtualprotect")||key.ends_with("!virtualquery")||key.ends_with("!deletefilea")||key.ends_with("!isprocessorfeaturepresent")) {
            expected=0; // invalid parameters or unsupported guest feature
        } else if(key.ends_with("!createdirectorya")||key.ends_with("!removedirectorya")) {
            expected=0;
        } else if(key.ends_with("!defwindowproca")||key.ends_with("!dispatchmessagea")||
                  key.ends_with("!getkeyboardstate")||key.ends_with("!isiconic")||
                  key.ends_with("!loadicona")||key.ends_with("!registerclassexa")||
                  key.ends_with("!setwindowpos")||key.ends_with("!showwindow")||
                  key.ends_with("!translatemessage")||key.ends_with("!unregisterclassa")||
                  key.ends_with("!updatewindow")||key.ends_with("!mapvirtualkeya")) {
            expected=0; // invalid handles/null output; valid cases exercised below
        } else if(key.ends_with("!directsoundcreate8")||key.ends_with("!directinput8create")) {
            expected=0x80070057u;
        } else if(key.ends_with("!showcursor")) {
            expected=0xffffffffu;
        } else if(key.ends_with("!setcursorpos")) {
            expected=1;
        } else if(key.ends_with("!getsystemmetrics")) {
            expected=640;
        } else if(key.ends_with("!systemparametersinfoa")) {
            expected=0;
        } else if(key.ends_with("!loadstringa")) {
            expected=0;
        } else if(key.ends_with("!messageboxa")) {
            bool caught=false;
            try{runtime.exports.at(key)(ctx,b);}catch(const std::runtime_error&){caught=true;}
            assert(caught);clear();return;
        } else if(key.ends_with("!enumwindows")||key.ends_with("!getwindowtexta")||key.ends_with("!destroywindow")) {
            expected=0;
        } else if(key.ends_with("!getsystemdirectorya")) {
            expected=20;
        } else if(key.ends_with("!getuserdefaultlcid")) {
            expected=0x409;
        } else if(key.ends_with("!isvalidlocale")||key.ends_with("!outputdebugstringa")||key.ends_with("!isbadreadptr")||key.ends_with("!isbadwriteptr")) {
            expected=0;
        } else if(key.ends_with("!isbadcodeptr")) {
            expected=1;
        } else if(key.ends_with("!duplicatehandle")||key.ends_with("!terminateprocess")||key.ends_with("!getlocaleinfoa")||key.ends_with("!getlocaleinfow")||key.ends_with("!comparestringa")||key.ends_with("!comparestringw")||key.ends_with("!getclientrect")||key.ends_with("!clienttoscreen")||key.ends_with("!peekmessagea")||key.ends_with("!postquitmessage")) {
            expected=0;
        } else if(key.ends_with("!cancelio")) {
            set(0,0xffffffffu);expected=0;
        } else if(key.ends_with("!createwindowexa")) {
            std::memcpy(b + 0x11000, "STATIC", 7);
            set(1, 0x11000);
            expected = runtime.next_hwnd;
        } else if(key.ends_with("!getversionexa")) {
            set(0, 0x11000);
            cars_store32(b, 0x11000, 156);
            expected = 1;
        } else if(key.ends_with("!setunhandledexceptionfilter")) {
            runtime.unhandled_exception_filter.store(0x401000);
            set(0, 0x402000);
            expected = 0x401000;
        } else if(key.ends_with("!raiseexception")) {
            set(0,0xe0001234u);set(1,1);set(2,2);set(3,0x11000);
            cars_store32(b,0x11000,0x1234);cars_store32(b,0x11004,0x5678);
            cars_store32(b,ctx.fs_base,0x300);cars_store32(b,ctx.fs_base+4,0x400);cars_store32(b,ctx.fs_base+8,0x280);
            cars_store32(b,0x300,0x320);cars_store32(b,0x304,0x401000);
            cars_store32(b,0x320,0xffffffffu);cars_store32(b,0x324,0x402000);
            ctx.eip_atual=0x401234;ctx.eax=42;ctx.mxcsr=0x3f80;
            bool caught=false;
            try{runtime.exports.at(key)(ctx,b);}catch(const CarsGuestFault& fault){
                caught=true;
                assert(fault.code==0xe0001234u&&fault.flags==1&&fault.parameter_count==2&&fault.parameters[0]==0x1234&&fault.parameters[1]==0x5678);
                const auto s=snapshot_seh(runtime,ctx,fault);
                assert(s.valid_chain&&s.chain.size()==2&&s.chain[1].second==0x402000);
                assert(cars_load32(s.record.data(),0)==fault.code&&cars_load32(s.record.data(),12)==0x401234);
                assert(cars_load32(s.context.data(),176)==42&&cars_load32(s.context.data(),184)==0x401234&&cars_load32(s.context.data(),228)==0x3f80);
            }
            assert(caught);clear();return;
        } else if(key.ends_with("!unhandledexceptionfilter")) {
            runtime.unhandled_exception_filter.store(0);expected=1;
        } else if(key.ends_with("!getlasterror")) {
            cars_store32(b, ctx.fs_base + 0x34, 23);
            expected = 23;
        } else if(key.ends_with("!setlasterror")) {
            set(0, 29);
        } else if(key.ends_with("!getmodulehandlea")) {
            expected = 0x400000;
        } else if(key.ends_with("!loadlibrarya")) {
            std::memcpy(b + 0x11000, "KERNEL32", 9);
            set(0, 0x11000);
            expected = 0x7d000000;
        } else if(key.ends_with("!freelibrary")) {
            runtime.modules.at(0x7d000000).references = 2;
            set(0, 0x7d000000);
            expected = 1;
        } else if(key.ends_with("!getprocaddress")) {
            std::memcpy(b + 0x11000, "GetModuleHandleA", 17);
            set(0, 0x7d000000);
            set(1, 0x11000);
            expected = runtime.thunk;
        } else if(key.ends_with("!getmodulefilenamea")) {
            set(1, 0x11000);
            set(2, 256);
            expected = static_cast<u32>(runtime.image_name.size());
        } else if(key.ends_with("!getcurrentprocess")) {
            expected = 0xffffffffu;
        } else if(key.ends_with("!getcurrentthread")) {
            expected = 0xfffffffeu;
        } else if(key.ends_with("!getcurrentprocessid")) {
            cars_store32(b, ctx.fs_base + 0x20, 4);
            expected = 4;
        } else if(key.ends_with("!getcurrentthreadid")) {
            cars_store32(b, ctx.fs_base + 0x24, 8);
            expected = 8;
        } else if(key.ends_with("!getcommandlinea")) {
            expected = 512;
        } else if(key.ends_with("!getstartupinfoa")) {
            set(0, 0x11000);
        } else if(key.ends_with("!getprocessheap")) {
            expected = Runtime::process_heap;
        } else if(key.ends_with("!heapcreate")) {
            expected = Runtime::process_heap + 1;
        } else if(key.ends_with("!heapalloc")) {
            set(0, Runtime::process_heap + 1);
            set(1, 8);
            set(2, 19);
            std::memset(b + 0x2000, 0xff, 40);
            expected = 0x2000;
        } else if(key.ends_with("!heaprealloc")) {
            set(0, Runtime::process_heap + 1);
            set(1, 8);
            set(2, 0x2000);
            set(3, 40);
            b[0x2000] = 0x21;
            expected = 0x2000;
        } else if(key.ends_with("!heapsize") || key.ends_with("!heapfree")) {
            set(0, Runtime::process_heap + 1);
            set(2, 0x2000);
            expected = key.ends_with("!heapsize") ? 40 : 1;
        } else if(key.ends_with("!heapdestroy")) {
            set(0, Runtime::process_heap + 1);
            expected = 1;
        } else if(key.ends_with("!initializecriticalsectionandspincount")) {
            set(0, 0x11120);
            set(1, 16);
            expected = 1;
        } else if(key.ends_with("!initializecriticalsection") ||
                  key.ends_with("!entercriticalsection") ||
                  key.ends_with("!leavecriticalsection") ||
                  key.ends_with("!deletecriticalsection")) {
            set(0, 0x11100);
        } else if(key.ends_with("!getenvironmentstrings") || key.ends_with("!getenvironmentstringsw")) {
            expected = 0x2000;
        } else if(key.ends_with("!freeenvironmentstringsa") || key.ends_with("!freeenvironmentstringsw")) {
            set(0, 0x2000);
            expected = 1;
        } else if(key.ends_with("!setenvironmentvariablea")) {
            std::memcpy(b + 0x11000, "TestVar", 8);
            std::memcpy(b + 0x11010, "Teste", 6);
            set(0, 0x11000);
            set(1, 0x11010);
            expected = 1;
        } else if(key.ends_with("!tlsalloc")) {
            expected = 0;
        } else if(key.ends_with("!tlssetvalue")) {
            set(1, 0x01234567);
            expected = 1;
        } else if(key.ends_with("!tlsgetvalue")) {
            expected = 0x01234567;
        } else if(key.ends_with("!tlsfree")) {
            expected = 1;
        } else if(key.ends_with("!getstdhandle")) {
            set(0, 0xfffffff6u);
            expected = Runtime::std_handle_base;
        } else if(key.ends_with("!setstdhandle")) {
            set(0, 0xfffffff5u);
            set(1, Runtime::std_handle_base + 2);
            expected = 1;
        } else if(key.ends_with("!getfiletype")) {
            set(0, Runtime::std_handle_base + 1);
            struct stat info {};
            assert(fstat(1, &info) == 0);
            expected = S_ISREG(info.st_mode) || S_ISBLK(info.st_mode) ? 1 :
                       S_ISCHR(info.st_mode) ? 2 : S_ISFIFO(info.st_mode) || S_ISSOCK(info.st_mode) ? 3 : 0;
        } else if(key.ends_with("!sethandlecount")) {
            set(0, 64);
            expected = 64;
        } else if(key.ends_with("!queryperformancecounter") || key.ends_with("!queryperformancefrequency")) {
            set(0, 0x11000);
            expected = 1;
        } else if(key.ends_with("!getsystemtime") || key.ends_with("!getlocaltime") ||
                  key.ends_with("!getsystemtimeasfiletime")) {
            set(0, 0x11000);
        } else if(key.ends_with("!gettickcount") || key.ends_with("!timegettime")) {
            runtime.boot_time = std::chrono::steady_clock::now() - std::chrono::seconds(3);
        } else if(key.ends_with("!getacp")) {
            expected = 1252;
        } else if(key.ends_with("!getoemcp")) {
            expected = 437;
        } else if(key.ends_with("!isvalidcodepage") || key.ends_with("!getcpinfo")) {
            set(0, 1252);
            if (argc == 2) set(1, 0x11000);
            expected = 1;
        } else if(key.ends_with("!multibytetowidechar") || key.ends_with("!widechartomultibyte")) {
            set(0, 1252);
            set(2, 0x11000);
            set(3, 0xffffffffu);
            set(4, 0x11010);
            set(5, 2);
            if (argc == 6) {
                b[0x11000] = 0x80;
                b[0x11001] = 0;
            } else {
                cars_store_n(b, 0x11000, 0x20ac, 2);
                cars_store_n(b, 0x11002, 0, 2);
            }
            expected = 2;
        } else if(key.ends_with("!getstringtypea") || key.ends_with("!getstringtypew")) {
            const unsigned offset = argc == 5 ? 1 : 0;
            if (offset) set(0, 0x409);
            set(offset, 1);
            set(offset + 1, 0x11000);
            set(offset + 2, 1);
            set(offset + 3, 0x11010);
            cars_store_n(b, 0x11000, 'A', 2);
            expected = 1;
        } else if(key.ends_with("!lcmapstringa") || key.ends_with("!lcmapstringw")) {
            set(0, 0x409);
            set(1, 0x100);
            set(2, 0x11000);
            set(3, 1);
            set(4, 0x11010);
            set(5, 1);
            cars_store_n(b, 0x11000, 'A', 2);
            expected = 1;
        } else if(key.ends_with("!getsysteminfo") || key.ends_with("!globalmemorystatus")) {
            set(0, 0x11000);
        } else if(key.ends_with("!getcurrentdirectorya")) {
            set(0, 10);
            set(1, 0x11000);
            expected = 3;
        } else if(key.ends_with("!setcurrentdirectorya") || key.ends_with("!getfileattributesa")) {
            std::memcpy(b + 0x11000, "C:\\", 4);
            set(0, 0x11000);
            expected = key.ends_with("!setcurrentdirectorya") ? 1 : 0x10;
        } else if(key.find("!interlocked") != std::string::npos) {
            set(0, 0x11000);
            if (argc == 2) set(1, 72);
            cars_store32(b, 0x11000, 10);
            expected = key.ends_with("increment") ? 11 : key.ends_with("decrement") ? 9 : 10;
        } else if(!key.ends_with("!sleep") && !key.ends_with("!exitprocess")) {
            throw std::runtime_error("Falta cenário de teste para " + key);
        }
        try {
            runtime.exports.at(key)(ctx, b);
            assert(!key.ends_with("!exitprocess"));
        } catch(const GuestExit& error) {
            assert(key.ends_with("!exitprocess") && error.code == 0);
            clear();
            return;
        }
        clear();
        if (key.ends_with("!heapalloc")) assert(b[0x2000] == 0 && b[0x2012] == 0 && b[0x2013] == 0xff);
        if (key.ends_with("!heaprealloc")) assert(b[0x2000] == 0x21 && b[0x2013] == 0 && b[0x2027] == 0);
        if (key.ends_with("!initializecriticalsectionandspincount")) assert(cars_load32(b, 0x11134) == 16);
        if (key.ends_with("!entercriticalsection")) assert(cars_load32(b, 0x11108) == 1);
        if (key.ends_with("!leavecriticalsection")) assert(cars_load32(b, 0x11104) == 0xffffffffu);
        if (key.ends_with("!deletecriticalsection")) assert(!runtime.critical_sections.contains(0x11100));
        if (key.ends_with("!getenvironmentstrings"))
            assert(std::string(reinterpret_cast<const char*>(b + 0x2000)) == "SYSTEMROOT=C:\\WINDOWS");
        if (key.ends_with("!getenvironmentstringsw"))
            assert(cars_load_n(b, 0x2000, 2) == 'S' && cars_load_n(b, 0x2002, 2) == 'Y');
        if (key.ends_with("!setenvironmentvariablea")) assert(runtime.environment.at("TESTVAR") == "Teste");
        if (key.ends_with("!tlsfree")) assert(cars_load32(b, ctx.fs_base + 0xe10) == 0);
        if (key.ends_with("!setstdhandle")) assert(runtime.std_handles[1] == Runtime::std_handle_base + 2);
        if (key.ends_with("!queryperformancecounter")) assert(cars_load32(b, 0x11000) > 0);
        if (key.ends_with("!queryperformancefrequency"))
            assert(cars_load32(b, 0x11000) == 10000000 && cars_load32(b, 0x11004) == 0);
        if (key.ends_with("!getsystemtime") || key.ends_with("!getlocaltime"))
            assert(cars_load_n(b, 0x11000, 2) >= 2020 && cars_load_n(b, 0x1100e, 2) < 1000);
        if (key.ends_with("!getsystemtimeasfiletime")) assert(cars_load32(b, 0x11004) != 0);
        if (key.ends_with("!gettickcount") || key.ends_with("!timegettime")) {
            assert(ctx.eax >= 3000 && ctx.eax < 4000);
            expected = ctx.eax;
        }
        if (key.ends_with("!getcpinfo")) assert(cars_load32(b, 0x11000) == 1 && b[0x11004] == '?');
        if (key.ends_with("!multibytetowidechar")) assert(cars_load_n(b, 0x11010, 2) == 0x20ac);
        if (key.ends_with("!widechartomultibyte")) assert(b[0x11010] == 0x80 && b[0x11011] == 0);
        if (key.ends_with("!getstringtypea") || key.ends_with("!getstringtypew"))
            assert((cars_load_n(b, 0x11010, 2) & 0x181) == 0x181);
        if (key.ends_with("!lcmapstringa") || key.ends_with("!lcmapstringw")) assert(b[0x11010] == 'a');
        if (key.ends_with("!getsysteminfo")) assert(cars_load32(b, 0x11004) == 4096);
        if (key.ends_with("!globalmemorystatus"))
            assert(cars_load32(b, 0x11000) == 32 && cars_load32(b, 0x11004) <= 100 && cars_load32(b, 0x11008));
        if (key.ends_with("!getcurrentdirectorya")) assert(std::strcmp(reinterpret_cast<const char*>(b + 0x11000), "C:\\") == 0);
        if (key.find("!interlocked") != std::string::npos)
            assert(cars_load32(b, 0x11000) == (key.ends_with("exchange") ? 72 : expected));
        assert(ctx.esp == 68 + 4 * argc && ctx.eip_atual == 0x12345678 && ctx.eax == expected);
        if(key.ends_with("!getmodulefilenamea"))
            assert(std::strcmp(reinterpret_cast<const char*>(b + 0x11000), runtime.image_name.c_str()) == 0);
        if(key.ends_with("!getstartupinfoa")) assert(cars_load32(b, 0x11000) == 68);
        if(key.ends_with("!setunhandledexceptionfilter")) {
            assert(runtime.unhandled_exception_filter.load() == 0x402000);
            ctx.esp = 64; cars_store32(b, 64, 0x12345678); cars_store32(b, 68, 0);
            runtime.exports.at(key)(ctx, b);
            assert(ctx.eax == 0x402000 && ctx.esp == 72 && runtime.unhandled_exception_filter.load() == 0);
        }
        if(key.ends_with("!setlasterror")) assert(cars_load32(b, ctx.fs_base + 0x34) == 29);
        if(key.ends_with("!getversionexa")) assert(cars_load32(b, 0x11000 + 12) == 2600);
        if(key.ends_with("!getprocaddress")) assert(cars_lookup(ctx, ctx.eax) == runtime.exports.at("kernel32.dll!getmodulehandlea"));
    };
#define CARS_IMPORT(dll, name, nargs, convention, handler) run(dll "!" #name, nargs);
#include "imports.def"
#undef CARS_IMPORT
    // Real temporary files, case-insensitive resolution and stdcall ABI.
    const auto old_root=runtime.game_root;
    char temp[]="/tmp/cars-fs-XXXXXX";const auto dir=mkdtemp(temp);assert(dir);
    runtime.game_root=std::filesystem::canonical(dir);runtime.game_cwd.clear();
    {std::ofstream f(runtime.game_root/"Demo.DAT",std::ios::binary);f<<"abcd";}
    auto invoke=[&](const char* name,std::initializer_list<u32> args){
        ctx.esp=64;cars_store32(b,64,0x12345678);unsigned i=0;for(auto v:args)cars_store32(b,68+4*i++,v);
        runtime.exports.at(std::string("kernel32.dll!")+name)(ctx,b);
        assert(ctx.esp==68+4*args.size()&&ctx.eip_atual==0x12345678);return ctx.eax;
    };
    std::memcpy(b+0x11000,"data\\..\\Demo.DAT",17);
    assert(invoke("getfullpathnamea",{0x11000,0,0,0})==12);
    assert(invoke("getfullpathnamea",{0x11000,260,0x11100,0x11080})==11);
    assert(std::strcmp(reinterpret_cast<char*>(b+0x11100),"C:\\Demo.DAT")==0);
    assert(cars_load32(b,0x11080)==0x11103);
    std::memcpy(b+0x11000,"*.dat",6);
    const auto search=invoke("findfirstfilea",{0x11000,0x11100});assert(search!=0xffffffffu);
    assert(std::strcmp(reinterpret_cast<char*>(b+0x11100+44),"Demo.DAT")==0&&cars_load32(b,0x11100+32)==4);
    assert(invoke("findnextfilea",{search,0x11100})==0&&cars_load32(b,ctx.fs_base+0x34)==18);
    assert(invoke("findclose",{search})==1);
    std::memcpy(b+0x11000,"demo.dat",9);
    std::memcpy(b+0x11000,"absent.dat",11);
    assert(invoke("createfilea",{0x11000,0x80000000u,1,0,3,0,0})==0xffffffffu&&cars_load32(b,ctx.fs_base+0x34)==2);
    std::memcpy(b+0x11000,"demo.dat",9);
    const auto file=invoke("createfilea",{0x11000,0xc0000000u,3,0,3,0,0});assert(file!=0xffffffffu);
    assert(invoke("getfilesize",{file,0})==4);
    assert(invoke("readfile",{file,0x11100,4,0x11080,0})==1&&cars_load32(b,0x11080)==4&&std::memcmp(b+0x11100,"abcd",4)==0);
    assert(invoke("setfilepointer",{file,1,0,0})==1);
    b[0x11100]='Z';assert(invoke("writefile",{file,0x11100,1,0x11080,0})==1);
    assert(invoke("flushfilebuffers",{file})==1);
    assert(invoke("cancelio",{file})==1);
    assert(invoke("duplicatehandle",{0xffffffffu,file,0xffffffffu,0x11080,0,0,2})==1);
    const auto duplicate=cars_load32(b,0x11080);
    assert(duplicate!=file&&invoke("closehandle",{file})==1);
    assert(invoke("getfilesize",{duplicate,0})==4&&invoke("closehandle",{duplicate})==1);
    {std::ifstream f(runtime.game_root/"Demo.DAT",std::ios::binary);std::string val;f>>val;assert(val=="aZcd");}
    // Real offset I/O and deferred completion on alertable wait.
    std::memcpy(b+0x11000,"Demo.DAT",9);
    const auto async=invoke("createfilea",{0x11000,0xc0000000u,3,0,3,0x40000000u,0});assert(async!=0xffffffffu);
    std::memset(b+0x11080,0,20);cars_store32(b,0x11088,1);
    bool completed=false;
    runtime.guest_callback=[&](X86Context&,u32 proc,std::span<const u32> args){
        assert(proc==0x11200&&args.size()==3&&args[0]==0&&args[1]==2&&args[2]==0x11080);
        completed=true;return 0;
    };
    assert(invoke("readfileex",{async,0x11100,2,0x11080,0x11200})==1);
    assert(!completed&&std::memcmp(b+0x11100,"Zc",2)==0);
    assert(invoke("getoverlappedresult",{async,0x11080,0x11110,0})==1&&cars_load32(b,0x11110)==2);
    assert(invoke("sleepex",{0,1})==0xc0&&completed);
    runtime.guest_callback={};assert(invoke("closehandle",{async})==1);
    // Read-only file section lifetime survives closing the source handle.
    runtime.vm_map_file=[](u32 addr,u32 len,int fd,std::uint64_t offset){
        char value[4]{};return addr==Runtime::vm_begin&&len==4096&&offset==0&&pread(fd,value,4,0)==4&&std::memcmp(value,"aZcd",4)==0;
    };
    runtime.vm_unmap_file=[](u32 addr,u32 len){return addr==Runtime::vm_begin&&len==4096;};
    std::memcpy(b+0x11000,"Demo.DAT",9);
    auto backing=invoke("createfilea",{0x11000,0x80000000u,1,0,3,0,0});assert(backing!=0xffffffffu);
    auto mapping=invoke("createfilemappinga",{backing,0,2,0,0,0});assert(mapping);
    assert(invoke("closehandle",{backing})==1);
    auto view=invoke("mapviewoffile",{mapping,4,0,0,0});assert(view==Runtime::vm_begin);
    assert(invoke("closehandle",{mapping})==1&&runtime.vm_mapped(view,4));
    assert(invoke("unmapviewoffile",{view+4})==0);
    assert(invoke("unmapviewoffile",{view})==1&&!runtime.vm_mapped(view,4));
    runtime.vm_map_file={};runtime.vm_unmap_file={};
    assert(invoke("getlogicaldrives",{})==4);
    std::memcpy(b+0x11000,"C:\\",4);assert(invoke("getdrivetypea",{0x11000})==3);
    assert(invoke("getdiskfreespaceexa",{0x11000,0x11100,0x11108,0x11110})==1);
    auto read64=[&](u32 p){return (std::uint64_t(cars_load32(b,p+4))<<32)|cars_load32(b,p);};
    assert(read64(0x11108)>0&&read64(0x11108)>=read64(0x11110)&&read64(0x11110)>=read64(0x11100));
    std::memcpy(b+0x11000,"D:\\",4);assert(invoke("getdrivetypea",{0x11000})==1);
    assert(invoke("getdiskfreespaceexa",{0x11000,0,0,0})==0);
    std::memcpy(b+0x11000,"testdir",8);assert(invoke("createdirectorya",{0x11000,0})==1);
    assert(std::filesystem::is_directory(runtime.game_root/"testdir"));
    assert(invoke("createdirectorya",{0x11000,0})==0);
    assert(invoke("removedirectorya",{0x11000})==1);
    std::filesystem::remove_all(runtime.game_root);runtime.game_root=old_root;
    // Unix epoch + 123 ms: 1970-01-01 Thursday, 00:00:00.123 UTC.
    const auto oldtz=std::getenv("TZ");const std::string tz=oldtz?oldtz:"";const bool hadtz=oldtz!=nullptr;
    const std::uint64_t epoch=116444736001230000ull;
    cars_store32(b,0x11000,u32(epoch));cars_store32(b,0x11004,u32(epoch>>32));
    assert(invoke("filetimetosystemtime",{0x11000,0x11100})==1);
    const unsigned fields[]={1970,1,4,1,0,0,0,123};
    for(unsigned i=0;i<8;++i)assert(cars_load_n(b,0x11100+2*i,2)==fields[i]);
    setenv("TZ","UTC3",1);tzset();
    assert(invoke("gettimezoneinformation",{0x11100})==0);
    assert(cars_load32(b,0x11100)==180&&cars_load_n(b,0x11100+70,2)==0&&cars_load32(b,0x11100+168)==0);
    setenv("TZ","EST5EDT,M3.2.0/2,M11.1.0/2",1);tzset();
    const auto seasonal=invoke("gettimezoneinformation",{0x11100});
    assert(seasonal==1||seasonal==2);
    assert(cars_load32(b,0x11100)==300&&cars_load32(b,0x11100+168)==u32(-60));
    assert(cars_load_n(b,0x11100+70,2)==11&&cars_load_n(b,0x11100+154,2)==3);
    setenv("TZ","UTC3",1);tzset();
    assert(invoke("filetimetolocalfiletime",{0x11000,0x11100})==1);
    const auto expected_local=epoch-3ull*3600*10000000;
    assert(cars_load32(b,0x11100)==u32(expected_local)&&cars_load32(b,0x11104)==u32(expected_local>>32));
    if(hadtz)setenv("TZ",tz.c_str(),1);else unsetenv("TZ");tzset();
    cars_store32(b,0x11004,0x80000000u);
    assert(invoke("filetimetosystemtime",{0x11000,0x11100})==0&&cars_load32(b,ctx.fs_base+0x34)==87);
    auto reg=[&](const char* n,std::initializer_list<u32> args){
        ctx.esp=64;cars_store32(b,64,0x12345678);unsigned i=0;for(auto v:args)cars_store32(b,68+4*i++,v);
        runtime.exports.at(std::string("advapi32.dll!")+n)(ctx,b);
        assert(ctx.esp==68+4*args.size()&&ctx.eip_atual==0x12345678);return ctx.eax;
    };
    std::memcpy(b+0x11000,"Software\\Test",14);
    assert(reg("regopenkeyexa",{0x80000001,0x11000,0,0x20019,0x11080})==2);
    assert(reg("regcreatekeya",{0x80000001,0x11000,0x11080})==0);
    const auto key= cars_load32(b,0x11080);
    std::memcpy(b+0x11020,"Volume",7);cars_store32(b,0x11040,42);
    assert(reg("regsetvalueexa",{key,0x11020,0,4,0x11040,4})==0);
    cars_store32(b,0x11084,2);
    assert(reg("regqueryvalueexa",{key,0x11020,0,0x11088,0x11100,0x11084})==234);
    assert(cars_load32(b,0x11084)==4);
    assert(reg("regqueryvalueexa",{key,0x11020,0,0x11088,0x11100,0x11084})==0);
    assert(cars_load32(b,0x11100)==42&&cars_load32(b,0x11088)==4);
    assert(reg("regclosekey",{key})==0);
    assert(reg("regopenkeyexa",{0x80000001,0x11000,0,0x20019,0x11080})==0);
    const auto ro=cars_load32(b,0x11080);
    assert(reg("regsetvalueexa",{ro,0x11020,0,4,0x11040,4})==5);
    assert(reg("regclosekey",{ro})==0);
    std::memcpy(b+0x11000,"TestMutex",10);
    const auto mx=invoke("createmutexa",{0,1,0x11000});
    const auto mx2=invoke("createmutexa",{0,0,0x11000});
    assert(mx!=mx2&&cars_load32(b,ctx.fs_base+0x34)==183);
    assert(invoke("waitforsingleobject",{mx2,0})==0);
    assert(invoke("releasemutex",{mx})==1&&invoke("releasemutex",{mx2})==1);
    assert(invoke("releasemutex",{mx})==0);
    assert(invoke("closehandle",{mx})==1&&invoke("closehandle",{mx2})==1);
    const auto ev=invoke("createeventa",{0,0,0,0});
    assert(invoke("waitforsingleobject",{ev,0})==258);
    assert(invoke("setevent",{ev})==1&&invoke("waitforsingleobject",{ev,0})==0);
    assert(invoke("waitforsingleobject",{ev,0})==258);
    const auto manual=invoke("createeventa",{0,1,1,0});
    cars_store32(b,0x11000,ev);cars_store32(b,0x11004,manual);
    assert(invoke("waitformultipleobjects",{2,0x11000,0,0})==1);
    assert(invoke("waitformultipleobjects",{2,0x11000,1,0})==258);
    assert(invoke("setevent",{ev})==1&&invoke("waitformultipleobjects",{2,0x11000,1,0})==0);
    assert(invoke("resetevent",{manual})==1&&invoke("waitforsingleobject",{manual,0})==258);
    assert(invoke("closehandle",{ev})==1&&invoke("closehandle",{manual})==1);
    // Synthetic PE32 resource tree with string id 0 ("Hi"). No game data.
    const auto saved_base=runtime.image_base,saved_size=runtime.image_size;
    runtime.image_base=0x10000;runtime.image_size=0x1000;
    std::memset(b+0x10000,0,0x1000);
    auto wr=[&](u32 off,u32 value){cars_store32(b,0x10000+off,value);};
    auto w16=[&](u32 off,u32 value){cars_store_n(b,0x10000+off,value,2);};
    w16(0,0x5a4d);wr(0x3c,0x80);wr(0x80,0x4550);w16(0x94,224);
    w16(0x98,0x10b);wr(0x98+92,16);wr(0x98+112,0x200);wr(0x98+116,0x100);
    w16(0x20e,1);wr(0x210,6);wr(0x214,0x80000020);
    w16(0x22e,1);wr(0x230,1);wr(0x234,0x80000040);
    w16(0x24e,1);wr(0x250,1033);wr(0x254,0x60);
    wr(0x260,0x300);wr(0x264,36);
    w16(0x300,2);w16(0x302,'H');w16(0x304,'i');
    auto loadstring=[&](u32 id,u32 cap){
        ctx.esp=64;cars_store32(b,64,0x12345678);cars_store32(b,68,0);
        cars_store32(b,72,id);cars_store32(b,76,0x11100);cars_store32(b,80,cap);
        runtime.exports.at("user32.dll!loadstringa")(ctx,b);
        assert(ctx.esp==84&&ctx.eip_atual==0x12345678);return ctx.eax;
    };
    assert(loadstring(0,8)==2&&std::strcmp(reinterpret_cast<char*>(b+0x11100),"Hi")==0);
    assert(loadstring(0,2)==1&&b[0x11100]=='H'&&b[0x11101]==0);
    assert(loadstring(16,8)==0&&b[0x11100]==0);
    wr(0x264,0xffffffffu);assert(loadstring(0,8)==0);
    runtime.image_base=saved_base;runtime.image_size=saved_size;
    auto user=[&](const char* name,std::initializer_list<u32> args){
        ctx.esp=64;cars_store32(b,64,0x12345678);unsigned i=0;for(auto v:args)cars_store32(b,68+4*i++,v);
        runtime.exports.at(std::string("user32.dll!")+name)(ctx,b);
        assert(ctx.esp==68+4*args.size()&&ctx.eip_atual==0x12345678);return ctx.eax;
    };
    assert(user("systemparametersinfoa",{0x10,0,0x11100,0})==1&&cars_load32(b,0x11100)==0);
    assert(user("systemparametersinfoa",{0x11,1,0,0})==1);
    assert(user("systemparametersinfoa",{0x10,0,0x11100,0})==1&&cars_load32(b,0x11100)==1);
    assert(user("systemparametersinfoa",{0x11,0,0,0})==1);
    assert(user("systemparametersinfoa",{0x30,0,0x11100,0})==1&&cars_load32(b,0x11108)==640&&cars_load32(b,0x1110c)==480);
    assert(user("systemparametersinfoa",{0x10,0,0,0})==0);
    assert(user("systemparametersinfoa",{0xffff,0,0,0})==0&&cars_load32(b,ctx.fs_base+0x34)==1439);
    assert(user("getsystemmetrics",{0})==640&&user("getsystemmetrics",{1})==480);
    assert(user("mapvirtualkeya",{'A',0})==0x1e);
    assert(user("mapvirtualkeya",{0x1e,1})=='A');
    assert(user("mapvirtualkeya",{0x36,1})==0x10);
    assert(user("mapvirtualkeya",{0x36,3})==0xa1);
    assert(user("mapvirtualkeya",{0xa3,4})==0xe01d);
    assert(user("mapvirtualkeya",{0xe01d,3})==0xa3);
    assert(user("mapvirtualkeya",{'A',2})=='A');
    assert(user("mapvirtualkeya",{0xffff,1})==0);
    assert(user("systemparametersinfoa",{0x17,2,0,0})==1);
    assert(user("systemparametersinfoa",{0x16,0,0x11100,0})==1&&cars_load32(b,0x11100)==2);
    assert(user("systemparametersinfoa",{112,0,0x11100,0})==1&&cars_load32(b,0x11100)==10);
    cars_store32(b,0x11100,8);cars_store32(b,0x11104,0);
    assert(user("systemparametersinfoa",{59,8,0x11100,0})==1);
    cars_store32(b,0x11104,123);
    assert(user("systemparametersinfoa",{58,8,0x11100,0})==1&&cars_load32(b,0x11104)==0);
    assert(user("loadicona",{0,32512})!=0);
    assert(user("loadicona",{0,32512})==user("loadicona",{0,32512}));
    assert(user("loadicona",{0,101})==0);
    assert(user("registerclassexa",{0})==0);
    // Contract test created a STATIC window earlier; clean that test object.
    runtime.hwnds.clear();runtime.window_titles.clear();
    assert(user("enumwindows",{0x11000,0})==1);
    assert(user("enumwindows",{0,0})==0);
    std::memcpy(b+0x11000,"STATIC",7);std::memcpy(b+0x11020,"Test title",11);
    const auto wh=user("createwindowexa",{0,0x11000,0x11020,0,0,0,64,64,0,0,0,0});
    assert(user("getclientrect",{wh,0x11100})==1&&cars_load32(b,0x11108)==64&&cars_load32(b,0x1110c)==64);
    cars_store32(b,0x11100,12);cars_store32(b,0x11104,15);
    assert(user("clienttoscreen",{wh,0x11100})==1&&cars_load32(b,0x11100)==12);
    assert(wh&&user("getwindowtexta",{wh,0x11100,5})==4&&std::strcmp(reinterpret_cast<char*>(b+0x11100),"Test")==0);
    bool callback_required=false;
    try{user("enumwindows",{0x11000,0});}catch(const std::runtime_error&){callback_required=true;}
    assert(callback_required);
    assert(user("destroywindow",{wh})==1&&user("getwindowtexta",{wh,0x11100,32})==0);
    assert(user("enumwindows",{0x11000,0})==1);
    std::memset(b+0x11080,0,48);cars_store32(b,0x11080,48);
    cars_store32(b,0x11088,0x11000);cars_store32(b,0x110a8,0x11040);
    std::memcpy(b+0x11040,"TestClass",10);
    const auto atom=user("registerclassexa",{0x11080});assert(atom>=0xc000);
    assert(user("registerclassexa",{0x11080})==0);
    // Move the synthetic call frame higher to leave room for CREATESTRUCT.
    unsigned messages=0;
    runtime.guest_callback=[&](X86Context&,u32 proc,std::span<const u32> args){
        assert(proc==0x11000&&args.size()==4);
        assert(args[1]==(messages++==0?0x81u:1u));
        assert(cars_load32(b,args[3]+20)==64);
        return args[1]==0x81?1u:0u;
    };
    const auto custom=user("createwindowexa",{0,atom,0x11020,0,0,0,64,64,0,0,0,0});
    assert(custom&&messages==2);
    assert(user("defwindowproca",{custom,0x81,0,0})==1);
    assert(user("showwindow",{custom,5})==0&&user("showwindow",{custom,0})==1);
    // DirectInput dynamic module / PE32 COM smoke test.
    runtime.heap=0x10000;runtime.heap_end=0x10800;
    const std::uint8_t iid[]={0x30,0x80,0x79,0xbf,0x3a,0x48,0xa2,0x4d,0xaa,0x99,0x5d,0x64,0xed,0x36,0x97,0};
    const std::uint8_t keyguid[]={0x61,0x2b,0x1d,0x6f,0xa0,0xd5,0xcf,0x11,0xbf,0xc7,0x44,0x45,0x53,0x54,0,0};
    std::memcpy(b+0x11080,iid,16);std::memcpy(b+0x11090,keyguid,16);
    auto di_call=[&](X86Handler handler,std::initializer_list<u32> args){
        ctx.esp=64;cars_store32(b,64,0x12345678);unsigned i=0;for(auto v:args)cars_store32(b,68+4*i++,v);
        handler(ctx,b);assert(ctx.esp==68+4*args.size()&&ctx.eip_atual==0x12345678);return ctx.eax;
    };
    assert(runtime.exports.at("dsound.dll!#11")==runtime.exports.at("dsound.dll!directsoundcreate8"));
    cars_store32(b,0x110a0,0xffffffffu);
    assert(di_call(runtime.exports.at("dsound.dll!#11"),{0,0x110a0,0})==0x88780078u);
    assert(cars_load32(b,0x110a0)==0);
    assert(di_call(runtime.exports.at("dsound.dll!#11"),{0,0x110a0,1})==0x80040110u);
    assert(di_call(runtime.exports.at("dsound.dll!#11"),{0,0,0})==0x80070057u);
    assert(di_call(runtime.exports.at("dinput8.dll!directinput8create"),{0x400000,0x800,0x11080,0x110a0,0})==0);
    const auto di=cars_load32(b,0x110a0);
    auto method=[&](u32 obj,unsigned slot){return cars_lookup(ctx,cars_load32(b,cars_load32(b,obj)+slot*4));};
    assert(di&&di_call(method(di,3),{di,0x11090,0x110a4,0})==0);
    const auto dev=cars_load32(b,0x110a4);
    assert(dev&&di_call(method(dev,9),{dev,256,0x11100})==0x8007000cu);
    std::memset(b+0x110b0,0,24);cars_store32(b,0x110b0,24);cars_store32(b,0x110b4,16);cars_store32(b,0x110bc,256);
    assert(di_call(method(dev,11),{dev,0x110b0})==0);
    assert(di_call(method(dev,13),{dev,custom,6})==0);
    assert(di_call(method(dev,7),{dev})==0);
    runtime.directinput_keys[30]=0x80;
    assert(di_call(method(dev,9),{dev,256,0x11100})==0&&b[0x1111e]==0x80);
    assert(di_call(method(dev,2),{dev})==0&&di_call(method(di,2),{di})==0);
    runtime.cursor_display_count=0;
    assert(user("showcursor",{0})==0xffffffffu&&user("showcursor",{0})==0xfffffffeu);
    assert(user("showcursor",{1})==0xffffffffu&&user("showcursor",{1})==0);
    assert(user("setcursorpos",{900,0xffffffffu})==1&&runtime.cursor_pos[0]==639&&runtime.cursor_pos[1]==0);
    std::memset(b+0x11100,0xff,256);
    assert(user("getkeyboardstate",{0x11100})==1&&b[0x11100]==0&&b[0x111ff]==0);
    assert(user("showwindow",{custom,6})==0&&user("isiconic",{custom})==1);
    assert(user("showwindow",{custom,9})==1&&user("isiconic",{custom})==0);
    assert(user("setwindowpos",{custom,0,12,14,320,240,0x14})==1);
    assert(user("getclientrect",{custom,0x11100})==1&&cars_load32(b,0x11108)==320);
    runtime.guest_callback=[&](X86Context&,u32 proc,std::span<const u32> args){
        assert(proc==0x11000&&args[0]==custom);
        if(args.size()==2)return 1u;
        assert(args.size()==4&&args[1]==0x0f);return 0u;
    };
    assert(user("enumwindows",{0x11000,0})==1);
    assert(user("updatewindow",{custom})==1);
    std::memset(b+0x11100,0,28);cars_store32(b,0x11100,custom);cars_store32(b,0x11104,0x0f);
    assert(user("dispatchmessagea",{0x11100})==0&&user("translatemessage",{0x11100})==0);
    assert(user("unregisterclassa",{atom,0})==0);
    assert(user("destroywindow",{custom})==1);
    assert(user("unregisterclassa",{atom,0})==1);
    runtime.guest_callback={};
    assert(invoke("getsystemdirectorya",{0,0})==20);
    assert(invoke("getsystemdirectorya",{0x11100,260})==19);
    assert(std::strcmp(reinterpret_cast<char*>(b+0x11100),"C:\\Windows\\System32")==0);
    assert(invoke("getsystemdirectorya",{0,260})==0);
    assert(invoke("getuserdefaultlcid",{})==0x409);
    assert(invoke("isvalidlocale",{0x409,1})==1);
    assert(invoke("isvalidlocale",{0xffff,1})==0);
    assert(invoke("isbadreadptr",{0x11100,16})==0);
    assert(invoke("isbadwriteptr",{0x11100,16})==0);
    assert(invoke("isbadreadptr",{0,4})==1);
    assert(invoke("isbadwriteptr",{0x11fff,2})==1);
    assert(invoke("isbadreadptr",{0,0})==0);
    assert(invoke("outputdebugstringa",{0x11100})==0);
    assert(invoke("getlocaleinfoa",{0x409,0x1004,0,0})==5);
    assert(invoke("getlocaleinfoa",{0x409,0x1004,0x11100,5})==5);
    assert(std::strcmp(reinterpret_cast<char*>(b+0x11100),"1252")==0);
    assert(invoke("getlocaleinfow",{0x409,0x20001004,0x11100,2})==2&&cars_load32(b,0x11100)==1252);
    assert(invoke("getlocaleinfoa",{0x409,0x1004,0x11100,1})==0);
    std::memcpy(b+0x11000,"Abc",4);std::memcpy(b+0x11010,"abc",4);
    assert(invoke("comparestringa",{0x409,1,0x11000,0xffffffffu,0x11010,0xffffffffu})==2);
    cars_store_n(b,0x11000,'1',2);cars_store_n(b,0x11010,'2',2);
    assert(invoke("comparestringw",{0x409,0,0x11000,1,0x11010,1})==1);
    runtime.quit_pending=false;
    assert(user("peekmessagea",{0x11100,0,0,0,0})==0);
    assert(user("postquitmessage",{42})==0);
    assert(user("peekmessagea",{0x11100,0,0,0,0})==1&&cars_load32(b,0x11104)==0x12&&cars_load32(b,0x11108)==42);
    assert(user("peekmessagea",{0x11100,0,0,0,1})==1);
    assert(user("peekmessagea",{0x11100,0,0,0,1})==0);
    bool terminated=false;
    try{invoke("terminateprocess",{0xffffffffu,17});}catch(const GuestExit& ex){terminated=ex.code==17;}
    assert(terminated);
    // Indexed heap regression: mixed sizes, coalescing, moving and in-place resize.
    {
        const auto h=invoke("heapcreate",{0,0,4096});
        assert(h);
        const auto a=invoke("heapalloc",{h,8,64}), b2=invoke("heapalloc",{h,8,128}), d=invoke("heapalloc",{h,0,64});
        assert(a&&b2&&d&&a!=b2&&b2!=d);
        b[a]=0x7b;
        assert(invoke("heapfree",{h,0,b2})==1);
        assert(invoke("heaprealloc",{h,16,a,128})==a&&b[a]==0x7b);
        assert(invoke("heaprealloc",{h,0,a,32})==a);
        const auto moved=invoke("heaprealloc",{h,8,a,512});
        assert(moved&&b[moved]==0x7b&&b[moved+511]==0);
        assert(invoke("heapalloc",{h,0,4096})==0);
        assert(invoke("heapfree",{h,0,d})==1&&invoke("heapfree",{h,0,moved})==1);
        assert(invoke("heapdestroy",{h})==1);
        const auto h2=invoke("heapcreate",{0,0,0});
        std::vector<u32> ptrs;
        for(unsigned i=0;i<512;++i){auto p=invoke("heapalloc",{h2,0,8});assert(p);ptrs.push_back(p);}
        for(unsigned i=0;i<ptrs.size();i+=2)assert(invoke("heapfree",{h2,0,ptrs[i]})==1);
        for(unsigned i=0;i<256;++i)assert(invoke("heapalloc",{h2,0,8}));
        assert(invoke("heapdestroy",{h2})==1);
        assert(runtime.heap_free_ranges.size()==runtime.heap_free_sizes.size());
    }
    // DuplicateHandle must turn the current-thread pseudo handle into a
    // real waitable handle, referencing the same scheduler object.
    {
        auto current=std::make_shared<Runtime::SyncObject>();
        current->thread=true;current->event=true;current->manual=true;
        current->tid=cars_load32(b,ctx.fs_base+0x24);
        runtime.threads_by_tid[current->tid]=current;
        assert(invoke("duplicatehandle",{0xffffffffu,0xfffffffeu,0xffffffffu,0x11100,0,0,2})==1);
        const auto handle=cars_load32(b,0x11100);
        assert(runtime.sync_handles.at(handle)==current);
        assert(invoke("getexitcodethread",{handle,0x11104})==1&&cars_load32(b,0x11104)==259);
        assert(invoke("closehandle",{handle})==1);
        runtime.threads_by_tid.clear();
    }
    // VM reservation/commit/query/decommit/release and invalid ranges.
    {
        runtime.vm_apply=[](u32 address,u32 size,u32){return address>=Runtime::vm_begin&&std::uint64_t(address)+size<=Runtime::vm_end;};
        const auto p=invoke("virtualalloc",{0,8192,0x2000,4});assert(p==Runtime::vm_begin);
        assert(!runtime.vm_mapped(p,1));
        assert(invoke("virtualalloc",{p,4096,0x1000,4})==p);
        assert(runtime.vm_mapped(p,4096)&&!runtime.vm_mapped(p,4097));
        assert(invoke("virtualquery",{p,0x11100,28})==28);
        assert(cars_load32(b,0x11110)==0x1000&&cars_load32(b,0x11114)==4);
        assert(invoke("virtualprotect",{p,4096,2,0x11120})==1&&cars_load32(b,0x11120)==4);
        assert(invoke("virtualfree",{p,4096,0x4000})==1&&!runtime.vm_mapped(p,1));
        assert(invoke("virtualfree",{p,0,0x8000})==1&&runtime.vm_allocations.empty());
        assert(invoke("virtualalloc",{0x400000,4096,0x3000,4})==0);
        assert(invoke("isprocessorfeaturepresent",{3})==1&&invoke("isprocessorfeaturepresent",{8})==1);
        assert(invoke("isprocessorfeaturepresent",{10})==0);
        runtime.vm_apply={};
    }
    // Ordinary x86 registration-chain unwind invokes the guest handler and
    // preserves the target frame. Test ABI and flags without executing x86.
    {
        auto old=ctx;
        ctx.esp=0x10000;
        cars_store32(b,ctx.fs_base,0x10500);cars_store32(b,ctx.fs_base+4,0x11000);cars_store32(b,ctx.fs_base+8,0xf000);
        cars_store32(b,0x10500,0x10520);cars_store32(b,0x10504,0x401000);
        cars_store32(b,0x10520,0xffffffffu);cars_store32(b,0x10524,0x401020);
        cars_store32(b,ctx.esp,0x12345678);cars_store32(b,ctx.esp+4,0x10520);
        cars_store32(b,ctx.esp+8,0);cars_store32(b,ctx.esp+12,0);cars_store32(b,ctx.esp+16,42);
        unsigned calls=0;
        runtime.guest_callback_cdecl=[&](X86Context&,u32 proc,std::span<const u32> args){
            assert(proc==0x401000&&args.size()==4&&args[1]==0x10500);
            assert(cars_load32(b,args[0])==0xc0000027u&&(cars_load32(b,args[0]+4)&2u));
            assert(cars_load32(b,args[2]+176)==42);++calls;return 1;
        };
        runtime.exports.at("kernel32.dll!rtlunwind")(ctx,b);
        assert(calls==1&&ctx.esp==0x10014&&ctx.eip_atual==0x12345678&&ctx.eax==42);
        assert(cars_load32(b,ctx.fs_base)==0x10520);
        cars_store32(b,ctx.fs_base,0xffffffffu);ctx=old;runtime.guest_callback_cdecl={};
    }
    // Optional movie backend: explicit failure and stdcall ABI, no fake handles.
    {
        auto bink=[&](const char* name,std::initializer_list<u32> args){
            ctx.esp=64;ctx.ebx=0xabcdef12;ctx.esi=0x12345678;
            cars_store32(b,64,0x12345678);
            unsigned i=0;for(auto v:args)cars_store32(b,68+4*i++,v);
            runtime.exports.at(std::string("binkw32.dll!")+name)(ctx,b);
            assert(ctx.esp==68+4*args.size()&&ctx.eip_atual==0x12345678);
            assert(ctx.ebx==0xabcdef12&&ctx.esi==0x12345678);
            return ctx.eax;
        };
        assert(bink("_binksetsoundsystem@8",{0x1234,0x5678})==0);
        assert(bink("_binkopendirectsound@4",{0x5678})==0);
        assert(bink("_binkopen@8",{0x11000,0})==0);
        assert(bink("_binkclose@4",{0})==0);
        bool caught=false;
        try{bink("_binkclose@4",{1});}catch(const std::runtime_error&){caught=true;}
        assert(caught);
    }
    unsigned signatures = 0;
    assert(find_import_abi("unknown.dll!no_signature") == nullptr);
    for (const auto& abi : import_abi) {
        const auto key = lower(std::string(abi.name));
        const auto* indexed = find_import_abi(key);
        assert(indexed && lower(std::string(indexed->name)) == key);
        assert(indexed->words == abi.words && indexed->callee_pops == abi.callee_pops);
        ++signatures;
        ctx.esp = 64;
        ctx.eax = 0xffffffff;
        ctx.ebx = 0x01234567;
        ctx.esi = 0x89abcdef;
        ctx.edi = 0x11112222;
        ctx.ebp = 0x33334444;
        cars_store32(b, ctx.esp, 0x12345678);
        cars_store32(b, ctx.fs_base + 0x34, 0);
        return_missing_import(ctx, b, abi);
        assert(ctx.esp == 68 + (abi.callee_pops ? 4 * abi.words : 0));
        assert(ctx.eax == 0 && ctx.eip_atual == 0x12345678 && cars_load32(b, ctx.fs_base + 0x34) == 120);
        assert(ctx.ebx == 0x01234567 && ctx.esi == 0x89abcdef && ctx.edi == 0x11112222 && ctx.ebp == 0x33334444);
    }
    std::cout << "Assinaturas da sondagem conferidas: " << signatures << '\n';
    std::cout << "Contratos Win32 conferidos: " << runtime.exports.size() << '\n';
}
