// cars_poc_run <jogo.exe> <libdxvk_d3d9.so>: mapeia o PE32 no espaço convidado, liga as importações ao dispatch e executa o entry recompilado.
#include "hle.hpp"
#include "missing_collector.hpp"
#include "seh.hpp"
#include "aot_scheduler.hpp"
#ifdef CARS_DIRECT_CONTEXT
#include "direct_context.hpp"
#endif
#ifdef CARS_HAS_UNICORN
#include "unicorn_cpu.hpp"
#endif
#include "import_abi.hpp"
#include "cars/pe.hpp"
#include "cars/coverage.hpp"
#include "dxvk_d3d9.hpp"
#include <algorithm>
#include <limits>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string_view>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>
#include <cerrno>
#include <fcntl.h>
#include <signal.h>

namespace {
volatile sig_atomic_t snapshot_fd = -1;
thread_local const X86Context* active_guest = nullptr;
void signal_snapshot(int number, siginfo_t* info, void*) {
    const auto saved_errno = errno;
    const auto* ctx = active_guest;
    {
        char line[256];
        auto* cursor = line;
        const auto append = [&](const char* value) {
            while (*value) *cursor++ = *value++;
        };
        const auto hex = [&](const char* name, std::uintptr_t value, unsigned width) {
            append(name);
            for (unsigned i = width; i > 0; --i)
                *cursor++ = "0123456789abcdef"[(value >> ((i - 1) * 4)) & 15];
        };
        append("[CARS] Snapshot nativo");
        hex(" sinal=0x", static_cast<unsigned>(number), 2);
        if (number != SIGUSR1 && info) hex(" host_va=0x", reinterpret_cast<std::uintptr_t>(info->si_addr), sizeof(std::uintptr_t) * 2);
        if (ctx) {
        hex(" EIP=0x", ctx->eip_atual, 8);
        hex(" EAX=0x", ctx->eax, 8);
        hex(" EBX=0x", ctx->ebx, 8);
        hex(" ECX=0x", ctx->ecx, 8);
        hex(" EDX=0x", ctx->edx, 8);
        hex(" ESI=0x", ctx->esi, 8);
        hex(" EDI=0x", ctx->edi, 8);
        hex(" EBP=0x", ctx->ebp, 8);
        hex(" ESP=0x", ctx->esp, 8);
        }
        *cursor++ = '\n';
        const int fd = snapshot_fd >= 0 ? snapshot_fd : STDERR_FILENO;
        (void)write(fd, line, static_cast<std::size_t>(cursor - line));
    }
    errno = saved_errno;
    if (number != SIGUSR1) (void)raise(number); // SA_RESETHAND restaura o tratamento fatal.
}
class GuestSignalProbe {
    static constexpr int signals[] = {SIGUSR1, SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP};
    struct sigaction previous[7]{};
    bool installed[7]{};
    std::vector<std::uint8_t> alternate;
    stack_t previous_stack{};
    bool stack_installed = false;
public:
    explicit GuestSignalProbe(const X86Context* context) {
        if (!context) return;
        alternate.resize(64 * 1024);
        stack_t stack{};
        stack.ss_sp = alternate.data();
        stack.ss_size = alternate.size();
        stack_installed = sigaltstack(&stack, &previous_stack) == 0;
        if (const char* path = std::getenv("CARS_NATIVE_CRASH"))
            snapshot_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        active_guest = context;
        for (unsigned i = 0; i < 7; ++i) {
#ifdef __ANDROID__
            if (signals[i] == SIGUSR1) continue;
#endif
            struct sigaction action {};
            sigemptyset(&action.sa_mask);
            action.sa_sigaction = &signal_snapshot;
            action.sa_flags = SA_SIGINFO | SA_ONSTACK | (signals[i] == SIGUSR1 ? SA_RESTART : SA_RESETHAND);
            installed[i] = sigaction(signals[i], &action, &previous[i]) == 0;
        }
    }
    ~GuestSignalProbe() {
        for (unsigned i = 0; i < 7; ++i)
            if (installed[i]) sigaction(signals[i], &previous[i], nullptr);
        active_guest = nullptr;
        if (snapshot_fd >= 0) close(snapshot_fd);
        snapshot_fd = -1;
        if (stack_installed) sigaltstack(&previous_stack, nullptr);
    }
};
void log_registers(const X86Context& ctx) {
    std::cerr << std::hex << " EIP=0x" << ctx.eip_atual << " EAX=0x" << ctx.eax
              << " EBX=0x" << ctx.ebx << " ECX=0x" << ctx.ecx << " EDX=0x" << ctx.edx
              << " ESI=0x" << ctx.esi << " EDI=0x" << ctx.edi << " EBP=0x" << ctx.ebp
              << " ESP=0x" << ctx.esp << std::dec << '\n';
}
std::uint32_t address_from_env(const char* key) {
    const char* raw = std::getenv(key);
    if (!raw || !*raw) return 0;
    char* end = nullptr;
    const auto value = std::strtoull(raw, &end, 0);
    if (*end || !value || value > 0xffffffffu)
        throw std::runtime_error(std::string("Endereço de sondagem inválido em ") + key);
    return static_cast<std::uint32_t>(value);
}
void trace_winmain(X86Context& ctx, std::uint8_t* base) {
    auto& rt = *cars::hle::g_rt;
    if (ctx.eip_atual == rt.winmain_callsite) {
        if(rt.measure_thunks){std::lock_guard lock(rt.thunk_mutex);rt.thunk_crt_complete=true;}
        std::cerr << "[MARCO A] WinMain 0x" << std::hex << rt.winmain_address
                  << " chamado de 0x" << rt.winmain_callsite << std::dec << '\n';
        log_registers(ctx);
    }
    rt.winmain(ctx, base);
}
void trace_missing(const X86Context& ctx, const std::uint8_t* base, std::uint32_t target) {
    const auto& rt = *cars::hle::g_rt;
    rt.recent_api_calls.dump(std::cerr);
    if(const char* file=std::getenv("CARS_MISSING_EDGES")){std::ofstream log(file,std::ios::app);log<<"missing\t"<<ctx.eip_atual<<'\t'<<target<<"\n";}
    std::cerr << "[CARS] Alvo indireto 0x" << std::hex << target << " desde 0x" << ctx.eip_atual << std::dec;
    for (const auto& section : rt.code_regions) {
        if (target < section.first || target >= section.end) continue;
        const auto offset = target - section.first;
        std::cerr << ", seção " << section.name;
        if (offset < section.original.size()) {
            const auto bytes = std::min<std::size_t>(16, section.original.size() - offset);
            unsigned changes = 0;
            for (std::size_t i = 0; i < bytes; ++i)
                changes += section.original[offset + i] != base[target + i];
            std::cerr << ", bytes divergentes do PE=" << changes << '/' << bytes;
        } else {
            std::cerr << ", endereço sem bytes no arquivo";
        }
        std::cerr << '\n';
        return;
    }
    std::cerr << ", fora das seções executáveis do PE\n";
}
void measure_thunk(const X86Context& ctx,std::uint32_t slot){
    auto& rt=*cars::hle::g_rt;
    std::lock_guard lock(rt.thunk_mutex);
    // Keep first 600 present intervals, then aggregate remaining intervals.
    const auto frame=std::min(rt.thunk_frame,600u);
    ++rt.thunk_counts[{rt.thunk_crt_complete?1u:0u,frame,ctx.eip_atual,slot}];
}
struct ThunkReport {
    cars::hle::Runtime& rt;
    ~ThunkReport(){
        if(!rt.measure_thunks)return;
        std::lock_guard lock(rt.thunk_mutex);
        std::cerr<<"[THUNK-METRIC] crt_complete="<<rt.thunk_crt_complete<<" presents="<<rt.thunk_frame<<" frame>=600 aggregated\n";
        for(const auto& [key,count]:rt.thunk_counts)
            std::cerr<<"[THUNK-COUNT]\t"<<key[0]<<'\t'<<key[1]<<'\t'<<std::hex<<key[2]<<'\t'<<key[3]<<std::dec<<'\t'<<count<<'\n';
    }
};
void trace_slot_change(const X86Context& ctx,std::uint32_t slot,std::uint32_t initial,std::uint32_t actual){
    std::cerr<<"[THUNK-MUTADO] EIP=0x"<<std::hex<<ctx.eip_atual<<" slot=0x"<<slot<<" PE=0x"<<initial<<" atual=0x"<<actual<<std::dec<<'\n';
}
void trace_return(const X86Context& ctx, std::uint32_t callsite, std::uint32_t expected) {
    std::cerr << "[CARS] RET de CALL em 0x" << std::hex << callsite << " esperava 0x" << expected
              << " mas seguiu para 0x" << ctx.eip_atual << " (ESP=0x" << ctx.esp << ')'
              << std::dec << '\n';
}
void trace_edge(const X86Context& ctx,std::uint32_t target,unsigned kind){
    auto& rt=*cars::hle::g_rt;
    if(rt.equivalence.is_open())rt.equivalence<<"edge\t"<<ctx.eip_atual<<'\t'<<target<<'\t'<<kind<<'\n';
}
void trace_api(const X86Context& ctx, std::uint32_t target) {
    if(auto* w=cars::hle::g_rt->window)if(int reason=w->stop_reason())throw cars::hle::GuestExit{reason};
    const auto& labels = cars::hle::g_rt->api_labels;
    const auto it = labels.find(target);
    if (it == labels.end()) return;
    auto& r=*cars::hle::g_rt;
    const auto key = cars::hle::lower(it->second);
    const auto* abi = cars::hle::find_import_abi(key);
    r.recent_api_calls.record(key, ctx.eip_atual, ctx.esp,
        abi ? std::optional<unsigned>(abi->words) : std::nullopt,
        [&](std::uint32_t at)->std::optional<std::uint32_t> {
            if (!r.mapped(at,4)) return std::nullopt;
            return cars_load32(r.base,at);
        }, r.equivalence.is_open() ? &r.equivalence : nullptr);
    auto count=++r.api_trace_counts[target];
    if(!std::getenv("CARS_TRACE_FULL")&&count>8&&(count&(count-1)))return;
    std::cerr << "[API] " << it->second << " count="<<count<<" tid="<<cars_load32(r.base,ctx.fs_base+0x24);
    log_registers(ctx);
}
void missing_import(X86Context& ctx, std::uint8_t* base) {
    const auto& pending = cars::hle::g_rt->unresolved_imports;
    const auto it = pending.find(ctx.indirect_target);
    if (it == pending.end()) throw std::runtime_error("Thunk de importação sem identificação");
    auto& rt = *cars::hle::g_rt;
    const auto key = cars::hle::lower(it->second);
    if (rt.lenient_imports || rt.missing_collector) {
        if (const auto* abi = cars::hle::find_import_abi(key)) {
            if (rt.missing_collector)
                rt.missing_collector->record("import=" + key,
                    "bytes=- size=0 eip=" + std::to_string(ctx.eip_atual) + " action=return-default");
            else
                std::cerr << "[FALTA] " << it->second << " (chamado de 0x" << std::hex
                          << ctx.eip_atual << std::dec << ")\n";
            cars::hle::return_missing_import(ctx, base, *abi);
            return;
        }
    }
    if (rt.missing_collector)
        rt.missing_collector->record("import=" + key,
            "bytes=- size=0 eip=" + std::to_string(ctx.eip_atual) + " action=stop-unknown-abi");
    throw std::runtime_error("Import sem HLE chamado: " + it->second +
                             " (EIP convidado " + std::to_string(ctx.eip_atual) + ")");
}
}

int cars::hle::run_guest(const char* pe_path, const char* library_path, WindowBackend& window, bool lenient_imports) {
    using namespace cars;
    try {
        const auto pe = Pe::load(pe_path);
        hle::GuestSpace gs;
        gs.map_rw(pe.image_base, pe.image_size);
        if (auto h = pe.view(0); !h.empty()) std::memcpy(gs.base + pe.image_base, h.data(), h.size());
        MissingCollector collector;
        hle::Runtime rt;
        if (const char* path = std::getenv("CARS_MISSING_COLLECTOR")) {
            if (!collector.open(path)) throw std::runtime_error("Cannot open CARS_MISSING_COLLECTOR");
            rt.missing_collector = &collector;
        }
        rt.base = gs.base; rt.lenient_imports = lenient_imports;
        rt.measure_thunks=std::getenv("CARS_MEASURE_THUNKS")!=nullptr;
        ThunkReport thunk_report{rt};
        const long host_page=sysconf(_SC_PAGESIZE);
        if(host_page!=4096&&host_page!=16384&&host_page!=65536)
            throw std::runtime_error("Unsupported host memory page size");
        rt.vm_page_size=static_cast<u32>(host_page);
        if(pe.image_base<Runtime::vm_end && u64(pe.image_base)+pe.image_size>Runtime::vm_begin)
            throw std::runtime_error("PE overlaps guest virtual memory arena");
        rt.vm_apply=[&gs](u32 address,u32 size,u32 protect){
            if(address<Runtime::vm_begin||u64(address)+size>Runtime::vm_end)return false;
            // AOT code is compiled elsewhere; x86 guest pages must never be host-executable.
            int access=PROT_NONE;
            if(protect==2||protect==0x10||protect==0x20)access=PROT_READ;
            else if(protect==4||protect==0x40)access=PROT_READ|PROT_WRITE;
            if(mprotect(gs.base+address,size,access)!=0)return false;
            if(!protect)madvise(gs.base+address,size,MADV_DONTNEED);
            return true;
        };
        rt.vm_map_file=[&gs,&rt](u32 address,u32 size,int fd,std::uint64_t offset){
            const auto page=rt.vm_page_size;
            if(!size||address<Runtime::vm_begin||u64(address)+size>Runtime::vm_end||
               address%page||size%page||offset%page||offset>std::uint64_t(std::numeric_limits<off_t>::max()))return false;
            // The arena was reserved in GuestSpace. Only this checked interval
            // may be replaced by a read-only file-backed mapping.
            return mmap(gs.base+address,size,PROT_READ,MAP_SHARED|MAP_FIXED,fd,static_cast<off_t>(offset))!=MAP_FAILED;
        };
        rt.vm_unmap_file=[&gs,&rt](u32 address,u32 size){
            if(!size||address<Runtime::vm_begin||u64(address)+size>Runtime::vm_end||
               address%rt.vm_page_size||size%rt.vm_page_size)return false;
            return mmap(gs.base+address,size,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED|MAP_NORESERVE,-1,0)!=MAP_FAILED;
        };
        rt.mapped=[&gs,&rt](u32 a,std::size_t n){
            if(a>=Runtime::vm_begin&&a<Runtime::vm_end)return rt.vm_mapped(a,n);
            return gs.mapped(a,n);
        };
        rt.image_base = pe.image_base;
        rt.image_size = pe.image_size;
        rt.game_root = std::filesystem::canonical(std::filesystem::absolute(pe_path).parent_path());
#ifndef __ANDROID__
        if (const char* game_dir = std::getenv("CARS_GAME_DIR"); game_dir && *game_dir) {
            rt.game_root = std::filesystem::canonical(game_dir);
            if (!std::filesystem::is_directory(rt.game_root / "data"))
                throw std::runtime_error("CARS_GAME_DIR precisa apontar para a pasta com data/");
        }
#endif
        rt.image_name = "C:\\" + std::filesystem::path(pe_path).filename().string();
        for (const auto& s : pe.sections) {
            auto v = pe.view(s.rva);
            const std::size_t n = std::min<std::size_t>(v.size(), s.virtual_size ? std::min(s.virtual_size, s.raw_size) : s.raw_size);
            if (n) std::memcpy(gs.base + pe.image_base + s.rva, v.data(), n);
            if (s.executable()) {
                const u32 b = pe.image_base + s.rva, e = b + std::max(s.virtual_size, s.raw_size);
                rt.code_regions.push_back({s.name, b, e, v.first(n), (s.characteristics & 0x80000000u) != 0});
                rt.text_begin = rt.text_begin ? std::min(rt.text_begin, b) : b; rt.text_end = std::max(rt.text_end, e);
            }
        }
        constexpr u32 stack_limit = 0x00200000;
        constexpr u32 stack_base = 0x00300000;
        constexpr u32 teb = 0x001FC000;
        constexpr u32 peb = 0x001FD000;
        if (pe.image_base < stack_base && u64(pe.image_base) + pe.image_size > teb)
            throw std::runtime_error("Imagem PE sobrepõe o TEB, PEB ou a pilha do convidado");
        gs.map_rw(teb, stack_limit - teb);
        gs.map_rw(stack_limit, stack_base - stack_limit);
        cars_store32(rt.base, teb + 0x00, 0xffffffffu);          // fim da cadeia de registros SEH
        cars_store32(rt.base, teb + 0x04, stack_base);
        cars_store32(rt.base, teb + 0x08, stack_limit);
        cars_store32(rt.base, teb + 0x18, teb);
        cars_store32(rt.base, teb + 0x20, 4);                  // ID do processo convidado
        cars_store32(rt.base, teb + 0x24, 8);                  // ID da thread inicial
        cars_store32(rt.base, teb + 0x30, peb);
        cars_store32(rt.base, peb + 0x08, pe.image_base);
#ifdef CARS_REAL_D3D9
        rt.heap_end=0x11000000; // 16 MiB bounded COM/shadow arena; stops before the Win32 heap.
#if defined(__ANDROID__) || defined(CARS_DIRECT_CONTEXT)
        rt.heap_arena_end=0x21000000; // 256 MiB demand-paged Win32 heap; not precommitted.
#endif
#endif
        gs.map_rw(rt.heap, rt.heap_end - rt.heap);             // objetos COM e vtables
        if (pe.image_base < rt.heap_arena_end && u64(pe.image_base) + pe.image_size > rt.heap_arena_begin)
            throw std::runtime_error("Imagem PE sobrepõe a arena dos heaps convidados");
        gs.map_rw(rt.heap_arena_begin, rt.heap_arena_end - rt.heap_arena_begin);
        const auto command_line = "\"" + rt.image_name + "\"";
        if (command_line.size() + 1 > rt.heap_end - rt.heap)
            throw std::runtime_error("Linha de comando não cabe no heap convidado");
        rt.command_line = rt.heap;
        std::memcpy(rt.base + rt.command_line, command_line.c_str(), command_line.size() + 1);
        rt.heap += static_cast<u32>((command_line.size() + 16) & ~std::size_t{15});
        const bool emulate=
#if defined(CARS_AOT_ONLY)
            false;
#elif defined(CARS_UNICORN_ONLY)
            true;
#else
            std::getenv("CARS_CPU_UNICORN")!=nullptr;
#endif
#ifndef CARS_HAS_UNICORN
        if(emulate)throw std::runtime_error("Runner compilado sem Unicorn");
#endif
        auto table = std::make_unique<X86Dispatch>();          // 8 MiB: fora da pilha do host
#ifndef CARS_UNICORN_ONLY
#if defined(__ANDROID__) && defined(CARS_AOT_ONLY)
        // Keep the generic validator for dynamic VM, file views and all misses.
        std::copy_n(gs.ranges.begin(),std::min(gs.ranges.size(),table->permanent.size()),
                    table->permanent.begin());
#endif
        if(!emulate)cars_registrar_funcoes(*table);
#endif                         // funções geradas, por endereço x86
#if defined(CARS_HOST_MIXED) && defined(CARS_HAS_UNICORN) && !defined(__ANDROID__)
        if (!emulate && std::getenv("CARS_CPU_MIXED")) {
            for (const auto& section : rt.code_regions)
                if (section.name == "fixed") table->diagnostic_regions.emplace_back(section.first,section.end);
            if (const char* path=std::getenv("CARS_DYNAMIC_GENERATIONS")) {
                for(const auto& [start,end]:cars::read_dynamic_generation_ranges(path)){
                    const auto source=std::find_if(rt.code_regions.begin(),rt.code_regions.end(),
                        [start,end](const auto& section){return start>=section.first&&end<=section.end;});
                    if(source==rt.code_regions.end())continue;
#if defined(CARS_DEBUG_AOT_WRITES)
                    if(cars_admitted_overlap(start,end))
                        throw std::runtime_error("Diagnostic region overlaps admitted AOT code");
#endif
                    table->diagnostic_regions.emplace_back(start,end);
                }
            }
            auto& regions=table->diagnostic_regions;
            std::sort(regions.begin(),regions.end());
            auto output=regions.begin();
            for(auto range:regions){
                if(output!=regions.begin()&&range.first<=(output-1)->second)
                    (output-1)->second=std::max((output-1)->second,range.second);
                else *output++=range;
            }
            regions.erase(output,regions.end());
            if (table->diagnostic_regions.empty())
                throw std::runtime_error("CARS_CPU_MIXED precisa de uma região fixed no PE");
        }
        const bool mixed = !table->diagnostic_regions.empty();
#endif
        rt.table = table.get();
        rt.unicorn_execution=emulate;
#ifdef CARS_DIRECT_CONTEXT
        std::ofstream missing_log;
        DirectContext direct(rt);
        DirectContext::Session direct_session(direct);
        if (!emulate) {
            if (const char* path=std::getenv("CARS_MISSING_BLOCKS")) {
                missing_log.open(path,std::ios::trunc);
                if (!missing_log) throw std::runtime_error("Cannot open missing-blocks.tsv");
                missing_log<<"eip_before_step\ttarget\tsection\n";
                missing_log.flush();
            }
            direct.log=missing_log.is_open()?&missing_log:nullptr;
            table->direct_fallback=&DirectContext::dispatch;
            if(rt.missing_collector) table->collect_aot_gap=&DirectContext::dispatch_aot_gap;
        }
#endif

        rt.window = &window;
        if(!emulate){
            // AOT guest callbacks use exactly the same generated dispatch table.
            // Missing entries may enter the verified direct-context interpreter.
            auto callback=[&](X86Context& outer,u32 entry,std::span<const u32> args,bool callee_pops)->u32{
                constexpr u32 callback_end=0x7efe0000;
                const auto bytes=4*(args.size()+1);
                if(!cars_in_exec(rt.table,entry)||outer.esp<bytes||!gs.mapped(outer.esp-static_cast<u32>(bytes),bytes))
                    throw std::runtime_error("Invalid AOT callback address or stack");
                X86Context nested=outer;nested.esp-=static_cast<u32>(bytes);nested.eip_atual=entry;nested.block_end=callback_end;
                cars_store32(rt.base,nested.esp,callback_end);
                for(size_t i=0;i<args.size();++i)cars_store32(rt.base,nested.esp+4+4*i,args[i]);
                while(nested.eip_atual!=callback_end){
                    if(int reason=window.stop_reason())throw GuestExit{reason};
                    x86_icall(nested,rt.base,nested.eip_atual);
                }
                const auto expected=outer.esp-(callee_pops?0u:static_cast<u32>(4*args.size()));
                if(nested.esp!=expected)throw std::runtime_error("AOT callback stack imbalance");
                return nested.eax;
            };
            rt.guest_callback=[callback](X86Context& outer,u32 entry,std::span<const u32> args){return callback(outer,entry,args,true);};
            rt.guest_callback_cdecl=[callback](X86Context& outer,u32 entry,std::span<const u32> args){return callback(outer,entry,args,false);};
        }
        // The guest may execute a substantial CRT initialization before
        // requesting graphics. Do not require a GPU before Direct3DCreate9.
        std::unique_ptr<graphics::DxvkD3d9> backend;
        rt.create_d3d9 = [&](unsigned sdk) -> void* {
            if(!backend)backend=std::make_unique<graphics::DxvkD3d9>(library_path);
            return backend->create_instance(sdk);
        };
        if(const char* file=std::getenv("CARS_EQ_TRACE")){
            if(emulate&&!std::getenv("CARS_COVERAGE"))throw std::runtime_error("Unicorn equivalence requires CARS_COVERAGE");
            rt.equivalence.open(file,std::ios::trunc);
            if(!rt.equivalence)throw std::runtime_error("Cannot open equivalence trace");
        }
        rt.trace = std::getenv("CARS_TRACE") != nullptr || std::getenv("CARS_COVERAGE") != nullptr || rt.equivalence.is_open(); rt.verify = std::getenv("CARS_VERIFY") != nullptr;
#if defined(__ANDROID__) && defined(CARS_DIRECT_CONTEXT)
        if (!emulate && !rt.trace && !rt.verify) {
            table->direct_fallback=&DirectContext::dispatch_batch;
            std::cerr<<"[CPU] batch_limit=64 collector="<<bool(rt.missing_collector)<<"\n";
        }
#endif
        rt.verify_triangle = rt.verify && std::getenv("CARS_VERIFY_TRIANGLE") != nullptr;
        rt.verify_indexed_quad = rt.verify && std::getenv("CARS_VERIFY_INDEXED_QUAD") != nullptr;
        if (const char* m = std::getenv("CARS_EXPECT_MUL")) rt.expect_mul = std::atoi(m);

        struct Cleanup {
            hle::Runtime& rt;
            ~Cleanup() {
                hle::release_all(rt);
                for (const auto& [handle, native] : rt.hwnds) {
                    (void)handle;
                    rt.window->destroy(native);
                }
            }
        } cleanup{rt};
        hle::ImportTable imports; hle::init_win32(imports); hle::init_d3d9(rt, imports);
        rt.exports = imports;
        for (const auto& [key, handler] : imports) {
            (void)handler;
            const auto dll = key.substr(0, key.find('!'));
            bool found = false;
            for (const auto& [handle, module] : rt.modules) {
                (void)handle;
                if (module.name == dll) { found = true; break; }
            }
            if (!found) rt.modules.emplace(rt.next_module++, hle::Runtime::Module{dll, 1});
        }
        for (const auto& imp : pe.imports) {                   // preenche a IAT com endereços de thunk registrados no dispatch
            auto it = imports.find(hle::lower(imp.dll) + "!" + hle::lower(imp.name));
            if (it != imports.end()) {
                auto [thunk, inserted] = rt.import_thunks.try_emplace(it->first, 0);
                if (inserted) thunk->second = hle::alloc_thunk(rt, it->second);
                if (rt.trace) rt.api_labels.try_emplace(thunk->second, imp.dll + "!" + imp.name);
                cars_store32(rt.base, imp.iat_va, thunk->second);
                continue;
            }
            const auto thunk = hle::alloc_thunk(rt, &missing_import);
            const auto name = imp.dll + "!" + imp.name;
            rt.unresolved_imports.emplace(thunk, name);
            if(rt.trace)std::cerr<<"[MISSING-IMPORT] "<<name<<'\n';
            if (rt.trace) rt.api_labels.emplace(thunk, name);
            cars_store32(rt.base, imp.iat_va, thunk);
        }

        std::cerr<<"[IMPORTS] total="<<std::dec<<pe.imports.size()
                 <<" unresolved="<<rt.unresolved_imports.size()<<" before_entry=1\n";
#if defined(__ANDROID__) && defined(CARS_DIRECT_CONTEXT) && __has_include("cars_startup_index.inc")
        if(!emulate){
            static constexpr u32 hints[]={
#include "cars_startup_index.inc"
            };
            const auto start=std::chrono::steady_clock::now();
            try{
                const auto ready=direct.prepare(hints,std::size(hints));
                const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now()-start).count();
                std::cerr<<"[PREDECODE] hints="<<std::size(hints)<<" ready="<<ready<<" ms="<<ms<<"\n";
            }catch(const std::bad_alloc&){
                std::cerr<<"[PREDECODE] skipped due to memory pressure\n";
            }
        }
#endif
        X86Context ctx; ctx.dispatch = table.get(); ctx.fs_base = teb;
        if(rt.measure_thunks)ctx.observe_thunk=&measure_thunk;
        if (rt.trace) {
            ctx.observe_icall = &trace_api;
            ctx.observe_edge = &trace_edge;

            ctx.observe_slot_change = &trace_slot_change;
            ctx.observe_return = &trace_return;
        }
        if (rt.trace || std::getenv("CARS_MISSING_EDGES"))
            ctx.observe_missing = &trace_missing;
        constexpr u32 sentinel = 0x7EFF0000;
        ctx.block_end=sentinel;
        ctx.esp = stack_base - 0x10 - 4; cars_store32(rt.base, ctx.esp, sentinel);
        rt.winmain_address = address_from_env("CARS_WINMAIN_VA");
        rt.winmain_callsite = address_from_env("CARS_WINMAIN_CALLSITE");
        if (!emulate && (rt.winmain_address || rt.winmain_callsite)) {
            if (!rt.winmain_address || !rt.winmain_callsite)
                throw std::runtime_error("Sondagem do WinMain exige endereço e origem da chamada");
            rt.winmain = cars_lookup(ctx, rt.winmain_address);
            if (!rt.winmain) throw std::runtime_error("WinMain da sondagem sem função gerada");
            cars_register(*table, rt.winmain_address, &trace_winmain);
        }
        auto entry = cars_lookup(ctx, pe.image_base + pe.entry_rva);
        if (!emulate&&!entry) throw std::runtime_error("entry sem função gerada");
        int code = 0;
        try {
            if (rt.trace) std::cerr << "[CARS] Entrada PE 0x" << std::hex << pe.image_base + pe.entry_rva
                                    << std::dec << ", imports sem HLE=" << rt.unresolved_imports.size() << '\n';
            const GuestSignalProbe signals(&ctx);
#ifdef CARS_HAS_UNICORN
            if(emulate){std::cerr<<"[UNICORN] Original PE32 CPU backend\n";hle::UnicornCpu cpu(rt,gs,teb,sentinel);cpu.run(ctx,pe.image_base+pe.entry_rva);}
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
            else if(mixed){
                std::cerr<<"[AOT] Modo misto de diagnóstico no PC\n";
                hle::UnicornCpu cpu(rt,gs,teb,sentinel,true);
                cpu.run(ctx,pe.image_base+pe.entry_rva);
            }
#endif
            else
#endif
            {
            std::cerr<<"[AOT] Generated CPU functions; optional verified .text direct-context fallback\n";
            ctx.eip_atual=pe.image_base+pe.entry_rva;
            std::function<void(const X86Context&)> observe;
#ifndef __ANDROID__
            if(const auto watch=address_from_env("CARS_WATCH_GUEST_DWORD")){
                if(!rt.mapped(watch,4))throw std::runtime_error("Guest watch address is unmapped");
                observe=[&rt,watch,prior=cars_load32(rt.base,watch),previous_ip=0u,
                         previous_tid=0u](const X86Context& current) mutable {
                    const auto value=cars_load32(rt.base,watch);
                    const auto tid=cars_load32(rt.base,current.fs_base+0x24);
                    if(value!=prior){
                        std::cerr<<"[GUEST-WATCH] address=0x"<<std::hex<<watch
                                 <<" old=0x"<<prior<<" new=0x"<<value
                                 <<" previous_eip=0x"<<previous_ip
                                 <<" current_eip=0x"<<current.eip_atual<<std::dec
                                 <<" previous_tid="<<previous_tid<<" tid="<<tid<<'\n';
                        prior=value;
                    }
                    previous_ip=current.eip_atual;
                    previous_tid=tid;
                };
            }
#endif
            AotScheduler scheduler(rt,ctx,sentinel,std::move(observe));
            scheduler.run(ctx);
#ifdef CARS_DIRECT_CONTEXT
            std::cerr<<"[AOT-FALLBACK] instructions="<<direct.instructions<<" unique_addresses="<<direct.unique_addresses()<<"\n";
#endif
            }
            code = static_cast<int>(ctx.eax);
        } catch (const hle::GuestExit& e) { code = e.code; }
        catch (const CarsGuestFault& e) {
            const auto snapshot=hle::snapshot_seh(rt,ctx,e);
            std::cerr<<"[CARS] Excecao convidada code=0x"<<std::hex<<e.code<<" eip=0x"<<e.address<<std::dec<<" cadeia_SEH="<<snapshot.chain.size()<<" valida="<<snapshot.valid_chain<<"; despacho/unwind pendentes\n";
            for(const auto& [frame,handler]:snapshot.chain)std::cerr<<"[SEH] frame=0x"<<std::hex<<frame<<" handler=0x"<<handler<<std::dec<<"\n";
            if(e.code==0xc000001du)std::cerr<<"[GUEST-ERROR] unsupported instruction at 0x"<<std::hex<<e.address<<std::dec<<"\n";
            throw;
        }
        catch (const std::exception&) {
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
            if(!cars_diagnostic_address(ctx.dispatch,ctx.eip_atual))
#endif
            {
                std::cerr << "[CARS] Estado na interrupção:";
                log_registers(ctx);
            }
            throw;
        }
        std::cerr << "[CARS] Presents=" << rt.presents << " verificados=" << rt.verified << " saída=" << code << '\n';
        if (rt.verify && (rt.verified != rt.presents || !rt.presents)) return 3;
        if (const char* expected = std::getenv("CARS_EXPECT_FRAMES"); expected && rt.verify) {
            const auto count = std::strtoul(expected, nullptr, 10);
            if (rt.presents != count || rt.verified != count) {
                std::cerr << "[ERRO] Quantidade de quadros verificados divergente. Esperado: " << count << '\n';
                return 3;
            }
        }
        return code;
    } catch (const CarsGuestFault& e) {
#ifdef __ANDROID__
        if(e.code==0xc000001du)return 86;
#endif
        std::cerr<<"[ERRO] "<<e.what()<<'\n';return 2;
    } catch (const std::exception& e) { std::cerr << "[ERRO] " << e.what() << '\n'; return 2; }
}

#if !defined(__ANDROID__) && !defined(CARS_RUNNER_NO_MAIN)
int main(int argc, char** argv) {
    const bool lenient = argc == 4 && std::string_view(argv[3]) == "--lenient-imports";
    if (lenient) {
        const auto actions = std::getenv("GITHUB_ACTIONS");
        if (!actions || std::string_view(actions) != "true") {
            std::cerr << "--lenient-imports é exclusivo da sondagem no CI\n";
            return 2;
        }
    }
    if (argc != 3 && !lenient) { std::cerr << "Uso: cars_poc_run <jogo.exe> <libdxvk_d3d9.so>\n"; return 2; }
    if (setenv("DXVK_WSI_DRIVER", "SDL2", 1) != 0) {
        std::cerr << "Falha ao selecionar o backend SDL2 do DXVK Native\n";
        return 2;
    }
    try {
        auto window = cars::hle::make_sdl2_window();
        return cars::hle::run_guest(argv[1], argv[2], *window, lenient);
    } catch (const std::exception& e) {
        std::cerr << "[ERRO] " << e.what() << '\n';
        return 2;
    }
}
#endif
