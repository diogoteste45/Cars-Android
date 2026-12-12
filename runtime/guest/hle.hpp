#pragma once
#include <deque>
#include "api_history.hpp"
#include <fstream>
// HLE do convidado x86: espaço de 4 GiB, objetos COM de 32 bits e thunks no X86Dispatch.
// Inclui o cars_runtime.hpp produzido por `carsrecomp --emit` (X86Context, X86Dispatch, cars_register...).
#include "cars_runtime.hpp"
#include <sys/mman.h>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <filesystem>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <bitset>
#include <chrono>
#include <array>
#include <unordered_set>
#include <stdexcept>
#include <string>
#include <span>
#include <vector>
#include <unordered_map>

namespace cars::hle {
using u32 = std::uint32_t;

struct GuestThreadExit { u32 code; };
struct GuestExit { int code; };                       // ExitProcess / fechar janela

struct WindowBackend {                                // única fronteira com SDL2 (ou GLFW/SDL3)
    virtual ~WindowBackend() = default;
    virtual void* create(const char* title, int x, int y, int w, int h) = 0;  // HWND nativo do DXVK Native
    virtual void pump() = 0;
    virtual void presented() {}
    virtual void file_read(std::uint32_t) {}
    virtual void load_progress(std::uint64_t, std::uint64_t) {}
    virtual void archive_opened(bool) {}
    virtual void read_keyboard(std::array<std::uint8_t,256>&,std::array<std::uint8_t,256>&) {}
    virtual int stop_reason() const { return 0; }
    virtual bool ease_main_cpu() const {return false;}
    virtual unsigned vertex_budget() const {return 1;}
    virtual u32 frame_interval_ms() const { return 0; }
    virtual void destroy(void* native) = 0;
};

struct GuestSpace {                                   // base + endereço_convidado = ponteiro do host
    std::uint8_t* base = nullptr;
    std::vector<std::pair<std::uint64_t,std::uint64_t>> ranges;
    bool mapped(u32 addr,std::size_t size) const {
        const auto end=std::uint64_t(addr)+size;if(end>(std::uint64_t{1}<<32))return false;
        for(const auto& [lo,hi]:ranges)if(addr>=lo&&end<=hi)return true;
        return false;
    }
    GuestSpace() {
        void* p = mmap(nullptr, std::size_t{1} << 32, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p == MAP_FAILED) throw std::runtime_error("mmap de 4 GiB falhou");
        base = static_cast<std::uint8_t*>(p);
    }
    ~GuestSpace() { if (base) munmap(base, std::size_t{1} << 32); }
    GuestSpace(const GuestSpace&) = delete; GuestSpace& operator=(const GuestSpace&) = delete;
    void map_rw(u32 addr, u32 size) {
        const u32 a = addr & ~4095u; const std::uint64_t end = (std::uint64_t{addr} + size + 4095) & ~std::uint64_t{4095};
        if (mprotect(base + a, end - a, PROT_READ | PROT_WRITE)) throw std::runtime_error("mprotect do espaço convidado falhou");
        ranges.emplace_back(a,end);
    }
};

struct ComObject {
    enum Kind : std::uint8_t { D3D9, Device, VertexBuffer, IndexBuffer, Texture, Surface, VertexDeclaration, VertexShader, PixelShader, Query } kind;
    void* real;
    unsigned guest_refs = 1;
    u32 size = 0, shadow = 0, usage = 0;
    u32 lock_offset = 0, lock_size = 0, lock_flags = 0;
    u32 index_buffer = 0;
    void* locked_native = nullptr;
    std::chrono::steady_clock::time_point lock_started{};
    u32 locked_pitch=0, locked_level=0, shadow_capacity=0;
    bool multithreaded_device=false;
};

class MissingCollector;
class PresentWorker;

struct Runtime {
    MissingCollector* missing_collector = nullptr;
    std::uint8_t* base = nullptr;
    std::function<bool(u32,std::size_t)> mapped;
    // Isolated guest virtual allocations. Never expose executable host pages.
    static constexpr u32 vm_begin=0x30000000u,vm_end=0x60000000u;
    u32 vm_page_size=4096;
    struct VmAllocation {u32 size,initial_protection;std::map<u32,u32> pages;};
    std::map<u32,VmAllocation> vm_allocations;
    std::function<bool(u32,u32,u32)> vm_apply; // address, bytes, guest PAGE_* (0 = decommit)
    std::function<bool(u32,u32,int,std::uint64_t)> vm_map_file;
    std::function<bool(u32,u32)> vm_unmap_file;
    std::set<u32> file_views;
    struct FileMapping {std::shared_ptr<int> file;std::uint64_t size;};
    std::map<u32,FileMapping> mapping_handles;
    u32 next_mapping_handle=0x77000000;
    // One byte per 4 KiB subpage, including on 16 KiB Android kernels.
    // Only single-subpage hits skip the allocation and protection trees.
    // Guest VM mutations are serialized by the cooperative scheduler.
#ifdef __ANDROID__
    std::vector<std::uint8_t> vm_access=std::vector<std::uint8_t>((vm_end-vm_begin)>>12);
#endif
    void vm_mark(u32 address,u32 n,bool accessible){
#ifdef __ANDROID__
        if(address<vm_begin||address>=vm_end||n>vm_end-address||((address|n)&4095))return;
        std::fill_n(vm_access.begin()+((address-vm_begin)>>12),n>>12,accessible?1:0);
#else
        (void)address;(void)n;(void)accessible;
#endif
    }
    bool vm_mapped(u32 address,std::size_t n) const {
        if(!n)return true;
        const auto end=std::uint64_t(address)+n;
        if(address<vm_begin||address>=vm_end||n>vm_end-address)return false;
#ifdef __ANDROID__
        if(n<=4096u-(address&4095u)&&vm_access[(address-vm_begin)>>12])return true;
#endif
        auto it=vm_allocations.upper_bound(address);
        if(it==vm_allocations.begin())return false;
        --it;
        if(end>std::uint64_t(it->first)+it->second.size)return false;
        for(std::uint64_t p=address&~std::uint64_t(vm_page_size-1);p<end;p+=vm_page_size){
            const auto pg=it->second.pages.find(static_cast<u32>(p));
            if(pg==it->second.pages.end()||pg->second==1)return false;
        }
        return true;
    }
    X86Dispatch* table = nullptr;
    WindowBackend* window = nullptr;
    std::function<void*(unsigned)> create_d3d9;       // devolve IDirect3D9* nativo (uma referência nova)
    u32 heap = 0x10000000, heap_end = 0x10100000;     // objetos e vtables do convidado
    struct CriticalSection { std::recursive_mutex mutex; u32 owner = 0, depth = 0; };
    std::mutex critical_sections_mutex;
    std::unordered_map<u32, std::shared_ptr<CriticalSection>> critical_sections;
    struct Module { std::string name; u32 references; };
    struct HeapBlock { u32 owner, capacity, size; };
    static constexpr u32 process_heap = 0x7C000000;
    u32 heap_arena_begin = 0x11000000, heap_arena_end = 0x13000000;
    u32 next_heap = process_heap + 1;
    std::map<u32, HeapBlock> heap_blocks;
    // Two indexes: address for coalescing, (size,address) for best fit.
    std::map<u32,u32> heap_free_ranges;
    std::set<std::pair<u32,u32>> heap_free_sizes;
    std::map<u32,std::uint64_t> heap_used;
    bool heap_index_initialized=false;
    std::map<u32, u32> heap_limits{{process_heap, 0}};
    std::map<std::string, std::string> environment{
        {"SYSTEMROOT", "C:\\WINDOWS"}, {"WINDIR", "C:\\WINDOWS"}};
    std::unordered_map<u32, bool> environment_blocks;
    std::atomic<u32> unhandled_exception_filter{0}; // guest address; dispatch not implemented yet
    std::mutex tls_mutex;
    std::bitset<64> tls_slots;
    std::unordered_set<u32> tls_tebs;
    static constexpr u32 std_handle_base = 0x7B000000;
    std::array<u32, 3> std_handles{std_handle_base, std_handle_base + 1, std_handle_base + 2};
    std::chrono::steady_clock::time_point boot_time = std::chrono::steady_clock::now();
    u32 image_base = 0, image_size = 0, command_line = 0;
    std::string image_name;
    struct FindCursor {std::vector<std::filesystem::path> paths;std::size_t next=0;};
    std::map<u32,FindCursor> find_handles;
    std::map<u32,std::shared_ptr<int>> file_handles;
    // One read-only descriptor per archive for the lifetime of this game.
    // Each CreateFile gets an independent cursor; DuplicateHandle shares it.
    std::map<std::pair<std::filesystem::path,std::string>,std::shared_ptr<int>> archives;
    std::map<u32,std::shared_ptr<std::int64_t>> archive_positions;
#ifdef __ANDROID__
    struct ArchiveStream {
        std::int64_t size=0, next=-1, start=0, end=0;
        bool enabled=true;
    };
    std::map<int,ArchiveStream> archive_streams;
#endif
    std::set<u32> overlapped_handles;
    struct IoCompletion {u32 handle,overlap,callback,error,bytes;};
    std::map<u32,std::vector<IoCompletion>> io_completions;
    struct IoResult {u32 handle,error,bytes;};
    std::map<u32,IoResult> io_results;
    u32 next_file_handle=0x7a000000;
    struct RegistryValue {u32 type;std::vector<std::uint8_t> data;};
    struct RegistryHandle {std::string path;u32 access;};
    std::map<std::string,std::map<std::string,RegistryValue>> registry_keys;
    std::map<u32,RegistryHandle> registry_handles;
    u32 next_registry_handle=0x79000000;
    struct SyncObject {
        bool event=false,manual=false;
        std::atomic<bool> signaled{false};
        // Diagnostic only. Repeated DirectSound notifications coalesce while
        // the event is pending, so preserve the earliest outstanding edge.
        std::atomic<std::int64_t> audio_edge_us{0};
        void signal_audio() {
            if (!signaled.load()) {
                const auto now = std::chrono::steady_clock::now().time_since_epoch();
                audio_edge_us.store(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
            }
            signaled.store(true);
        }
        u32 owner=0,depth=0;
        bool thread=false;
        u32 tid=0,suspend=0,exit_code=259;
        int priority=0;
    };
    u32 next_tid=12;
    std::map<u32,std::shared_ptr<SyncObject>> threads_by_tid;
    std::function<void(X86Context&,u32,u32,u32,u32,u32,std::shared_ptr<SyncObject>)> spawn_thread;
    std::function<void(u32)> release_thread_stack;
    std::function<bool(X86Context&,u32)> defer_wait;
    std::function<void(X86Context&,u32)> sleep_thread;
    std::function<void(X86Context&)> checkpoint_thread;
    std::function<void(X86Context&,std::chrono::steady_clock::time_point,std::function<bool()>)> block_thread;
    std::mutex sync_mutex;
    std::condition_variable sync_cv;
    std::map<u32,std::shared_ptr<SyncObject>> sync_handles;
    std::map<u32,std::uint64_t> wait_trace_counts;
    std::map<std::string,std::weak_ptr<SyncObject>> sync_names;
    u32 next_sync_handle=0x78000000;
    std::filesystem::path game_root;
    std::filesystem::path game_cwd;
    std::map<std::string, X86Handler> exports;
    std::unordered_map<u32, Module> modules;
    std::unordered_map<std::string, u32> import_thunks;
    u32 next_module = 0x7D000000;
    std::ofstream equivalence;
    ApiHistory recent_api_calls;
    std::unordered_map<u32, std::string> api_labels;
    std::unordered_map<u32, std::uint64_t> api_trace_counts;
    std::unordered_map<u32, std::string> unresolved_imports;
    u32 thunk = 0x7F000000;                           // endereços sem memória: só chaves do dispatch
    std::unordered_map<u32, void*> hwnds; u32 next_hwnd = 0x00010000;
    struct WindowClass {u32 atom,instance,procedure,style,icon;};
    std::map<std::string,WindowClass> window_classes;
    u32 next_class_atom=0xc000, next_icon=0x72000000;
    std::map<std::pair<u32,u32>,u32> icons;
    std::unordered_map<u32,u32> window_procs;
    std::unordered_map<u32,bool> window_visible;
    std::unordered_map<u32,bool> window_minimized;
    std::unordered_set<u32> window_dirty;
    std::int32_t cursor_display_count=0;
    std::array<u32,2> cursor_pos{0,0};
    std::array<std::uint8_t,256> keyboard_state{};
    // DirectInput uses guest COM objects, never host pointers.
    struct InputObject {
        unsigned kind=0,refs=1; // 0=factory, 1=keyboard, 2=mouse
        u32 format_size=0,cooperative=0,hwnd=0,buffer_size=0;
        bool acquired=false;
    };
    std::map<u32,InputObject> input_objects;
    // Android audio state owns its stream and host-only PCM buffers.
    std::shared_ptr<void> sound_state;
    std::map<u32,std::shared_ptr<void>> bink_movies;
    bool bink_sound_enabled=false;
    u32 input_factory_vtbl=0,input_device_vtbl=0;
    std::array<std::uint8_t,256> directinput_keys{};
    std::function<u32(X86Context&,u32,std::span<const u32>)> guest_callback;
    std::function<u32(X86Context&,u32,std::span<const u32>)> guest_callback_cdecl;
    std::unordered_map<u32,std::string> window_titles;
    std::unordered_map<u32,std::array<u32,4>> window_rects;
    // Isolated Windows desktop settings: never mutate Android/host preferences.
    struct DesktopSettings {
        u32 width=640,height=480;
        u32 beep=1,screen_saver_active=0,screen_saver_timeout=600;
        u32 keyboard_speed=31,keyboard_delay=1,mouse_speed=10,animation=1;
        std::array<u32,3> mouse{6,10,1};
        std::array<u32,4> work_area{0,0,640,480};
    } desktop;
    bool quit_pending=false;u32 quit_message=0;
    std::unordered_map<u32, ComObject> com;
    // Free guest LockRect ranges, keyed by capacity in bytes.
    std::multimap<u32, u32> free_rect_shadows;
    // Separate temporary buffer locks from surface locks to limit fragmentation.
    std::multimap<u32, u32> free_buffer_shadows;
    u32 vtbl_d3d9 = 0, vtbl_dev = 0, vtbl_vb = 0, vtbl_ib = 0;
    std::array<u32,6> vtbl_extra{};
    struct CodeRegion {
        std::string name;
        u32 first, end;
        std::span<const std::uint8_t> original;
        bool writable = false;
    };
    std::vector<CodeRegion> code_regions;
    u32 winmain_address = 0, winmain_callsite = 0;
    X86Handler winmain = nullptr;
    bool lenient_imports = false;
    bool unicorn_execution=false;
    bool aot_cooperative=false;
    std::shared_ptr<PresentWorker> present_worker;
    bool presenting=false;
    bool trace = false, verify = false;               // CARS_TRACE, CARS_VERIFY
    u32 text_begin = 0, text_end = 0;                 // faixa do .text recompilado (prova de origem)
    bool verify_triangle = false, verify_indexed_quad = false;
    int expect_mul = 0;                               // CARS_EXPECT_MUL: confere a fórmula de cor do PoC
    bool measure_thunks=false, thunk_crt_complete=false;
    std::mutex thunk_mutex;
    std::uint32_t thunk_frame=0;
    // key: phase (0 CRT, 1 application), present interval, EIP, slot
    std::map<std::array<u32,4>,std::uint64_t> thunk_counts;
    std::map<std::string,std::uint64_t> d3d_trace_counts;
    unsigned presents = 0, verified = 0; u32 last_color = 0;
};
extern Runtime* g_rt;

using ImportTable = std::map<std::string, X86Handler>;  // "dll.dll!Nome" em minúsculas
u32  alloc_thunk(Runtime&, X86Handler);
void init_d3d9(Runtime&, ImportTable&);               // vtables + imports de d3d9.dll
void init_win32(ImportTable&);                        // CreateWindowExA, Sleep, ExitProcess
void release_all(Runtime&);                           // devolve referências COM vazadas, dispositivos primeiro
std::string lower(std::string s);
int run_guest(const char* pe_path, const char* library_path, WindowBackend& window, bool lenient_imports = false);
std::unique_ptr<WindowBackend> make_sdl2_window();   // window_sdl2.cpp
}
