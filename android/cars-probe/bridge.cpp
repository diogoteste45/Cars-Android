#include "frame_profile.hpp"
#include "hle.hpp"
#include "pad_keyboard.hpp"
#include "cpu_share.hpp"
#include "vulkan_diagnostics.hpp"
#include <android/native_window_jni.h>
#include <jni.h>
#include <dlfcn.h>
#include <iostream>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sys/stat.h>
#include <cerrno>
#include <cstring>
#include <thread>
#include <condition_variable>
#include <vector>
#include <fcntl.h>
#include <unistd.h>
namespace {
std::mutex runtime_mutex;
std::atomic<bool> ease_cpu{true};
std::atomic<int> requested_stop{0},thermal_status{0},frame_cap{30};
std::atomic<bool> background{false};
std::mutex lifecycle_mutex;
std::condition_variable lifecycle_cv;
const char* stop_label(int reason){
    switch(reason){case 21:return "activity finishing";case 22:return "user requested diagnostic export";case 23:return "severe thermal status";case 24:return "surface destroyed";case 25:return "activity destroyed";default:return "other";}
}
std::atomic<uint32_t> input_mask{0};
std::atomic<uint64_t> presented_frames{0};
std::atomic<uint32_t> peak_ms{0};
std::atomic<uint64_t> interpreted{0}, reused{0}, pack_opens{0}, pack_hits{0},bytes_read{0};
struct Window final : cars::hle::WindowBackend {
    ANativeWindow* native;
    bool live=false;
    explicit Window(ANativeWindow* w):native(w){}
    ~Window() override {ANativeWindow_release(native);}
    void* create(const char* title,int,int,int w,int h) override {
        if(live)throw std::runtime_error("Only one Android guest window supported");
        live=true;std::cerr<<"[WINDOW] Android surface "<<title<<" requested "<<w<<"x"<<h<<"\n";return native;
    }
    // Block guest CPU work while hidden, but always allow a stop to wake it.
    // Android >=34 keeps the surface until actual detachment.
    mutable int last_thermal=-1;
    mutable std::chrono::steady_clock::time_point next_cooling{};
    mutable int logged_stop=0;
    int stop_reason() const override {
        if(background.load(std::memory_order_acquire)&&!requested_stop.load(std::memory_order_acquire)){
            std::unique_lock lock(lifecycle_mutex);
            std::cerr<<"[LIFECYCLE] paused in background\n";
            lifecycle_cv.wait(lock,[]{return !background.load()||requested_stop.load()!=0;});
            std::cerr<<"[LIFECYCLE] background pause ended\n";
        }
        const int status=thermal_status.load(std::memory_order_relaxed);
        if(status!=last_thermal){std::cerr<<"[THERMAL] Android status="<<status<<"\n";last_thermal=status;}
        const int reason=requested_stop.load(std::memory_order_acquire);
        if(reason){
            if(logged_stop!=reason){std::cerr<<"[STOP] reason="<<reason<<" ("<<stop_label(reason)<<") thermal="<<status<<"\n";logged_stop=reason;}
            return reason;
        }
        // Rate-limit CPU work too, including loading before the first frame.
        // At MODERATE insert a 2ms cooldown after each 8ms active window.
        if(status>=2){
            const auto now=std::chrono::steady_clock::now();
            if(next_cooling==std::chrono::steady_clock::time_point{})next_cooling=now+std::chrono::milliseconds(8);
            if(now>=next_cooling){
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                next_cooling=std::chrono::steady_clock::now()+std::chrono::milliseconds(8);
            }
        }else next_cooling={};
        return requested_stop.load(std::memory_order_acquire);
    }
    using Clock=std::chrono::steady_clock;
    uint64_t (*counter)()=nullptr;
    uint64_t first=0;
    Clock::time_point deadline{};
    cars::hle::u32 delay=0;
    Clock::time_point previous{};
    void file_read(uint32_t n) override {bytes_read.fetch_add(n,std::memory_order_relaxed);}
    void archive_opened(bool hit) override {
        ++pack_opens;
        if(hit)++pack_hits;
    }
    void load_progress(uint64_t n,uint64_t hits) override {
        interpreted.store(n,std::memory_order_relaxed);
        reused.store(hits,std::memory_order_relaxed);
    }
    void presented() override {
        if(counter)presented_frames.store(counter()-first,std::memory_order_relaxed);
        const auto now=Clock::now();
        if(previous!=Clock::time_point{}){
            auto ms=static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now-previous).count());
            auto old=peak_ms.load(std::memory_order_relaxed);
            while(old<ms&&!peak_ms.compare_exchange_weak(old,ms,std::memory_order_relaxed)){}
        }
        previous=now;
        const auto interval=std::chrono::microseconds(1000000/(thermal_status.load()>=2?15:frame_cap.load()));
        if(deadline==Clock::time_point{})deadline=now;
        deadline=std::max(now,deadline+interval);
        delay=static_cast<cars::hle::u32>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline-now).count());
    }
    bool ease_main_cpu() const override {
        const bool started=previous!=Clock::time_point{};
        const auto age=started?std::chrono::duration_cast<std::chrono::microseconds>(
            Clock::now()-previous).count():0;
        return cars::hle::ease_for_frame(ease_cpu.load(std::memory_order_relaxed),
            thermal_status.load(std::memory_order_relaxed),started,age,
            frame_cap.load(std::memory_order_relaxed));
    }
    unsigned vertex_budget() const override {
        const int status=thermal_status.load(std::memory_order_relaxed);
        if(status>=2)return 1;
        const auto available=std::thread::hardware_concurrency();
        return std::min(available?available:1u,status==1?4u:8u);
    }
    cars::hle::u32 frame_interval_ms() const override {return delay;}
    void read_keyboard(std::array<uint8_t,256>& dik,std::array<uint8_t,256>& vk) override {
        dik.fill(0);vk.fill(0);
        const auto mask=input_mask.load(std::memory_order_acquire);
        cars::hle::pad::apply(mask,dik,vk);
    }
    void pump() override {if(const int reason=stop_reason())throw cars::hle::GuestExit{reason};}
    void destroy(void*) override {live=false;}
};
struct Library {
    void* handle=nullptr;
    ~Library(){if(handle)dlclose(handle);}
    template<class T> T sym(const char* name){return reinterpret_cast<T>(dlsym(handle,name));}
};
std::string utf(JNIEnv* env,jstring str){
    if(!str)throw std::runtime_error("missing JNI string");
    const char* v=env->GetStringUTFChars(str,nullptr);
    if(!v)throw std::runtime_error("invalid JNI string");
    std::string s(v);env->ReleaseStringUTFChars(str,v);return s;
}
struct Log {
    int old=-1;
    explicit Log(const std::string& file){
        int fd=open(file.c_str(),O_WRONLY|O_APPEND|O_CREAT|O_CLOEXEC,0600);
        if(fd<0)throw std::runtime_error("log open failed");
        old=dup(STDERR_FILENO);if(old<0||dup2(fd,STDERR_FILENO)<0){close(fd);if(old>=0)close(old);throw std::runtime_error("log redirect failed");}
        close(fd);setvbuf(stderr,nullptr,_IONBF,0);
    }
    ~Log(){std::cerr.flush();std::fflush(stderr);dup2(old,STDERR_FILENO);close(old);}
};
void append_file(const std::string& path,const char* label){
    std::ifstream file(path);if(!file)return;std::cerr<<"\n["<<label<<"]\n";
    std::string line;while(std::getline(file,line))std::cerr<<line<<"\n";
}
}
extern "C" JNIEXPORT jboolean JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_prepareRun(JNIEnv*,jobject,jint cap,jboolean eco){
    std::unique_lock lock(runtime_mutex,std::try_to_lock);
    if(!lock.owns_lock())return JNI_FALSE;
    requested_stop.store(0,std::memory_order_release);thermal_status.store(0);background.store(false);input_mask.store(0);presented_frames.store(0);peak_ms.store(0);interpreted=0;reused=0;pack_opens=0;pack_hits=0;
    ease_cpu.store(eco==JNI_TRUE);bytes_read=0;frame_cap=cap==60?60:30;
    return JNI_TRUE;
}
extern "C" JNIEXPORT void JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_setInput(JNIEnv*,jobject,jint mask){input_mask.store(static_cast<uint32_t>(mask),std::memory_order_release);}
extern "C" JNIEXPORT void JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_setThermal(JNIEnv*,jobject,jint status){thermal_status.store(status,std::memory_order_relaxed);}
extern "C" JNIEXPORT void JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_setBackground(JNIEnv*,jobject,jboolean value){
    {std::lock_guard lock(lifecycle_mutex);background.store(value==JNI_TRUE,std::memory_order_release);}
    lifecycle_cv.notify_all();
}
extern "C" JNIEXPORT jlong JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_frameCount(JNIEnv*,jobject){return static_cast<jlong>(presented_frames.load(std::memory_order_relaxed));}
extern "C" JNIEXPORT void JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_requestStop(JNIEnv*,jobject,jint reason){
    {std::lock_guard lock(lifecycle_mutex);int expected=0;requested_stop.compare_exchange_strong(expected,reason,std::memory_order_acq_rel);}
    lifecycle_cv.notify_all();
}
extern "C" JNIEXPORT jstring JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_runProbe(JNIEnv* env,jobject,jstring input,jstring logfile,jobject surface,jstring libdir,jstring driverdir,jstring mode,jstring diagdir,jstring backend,jboolean collect_missing) {
    std::lock_guard guard(runtime_mutex);
    try{
        auto path=utf(env,input),dir=utf(env,diagdir),libs=utf(env,libdir),driver=utf(env,driverdir),selection=utf(env,mode);
        Log capture(utf(env,logfile));
        cars::perf::profile.begin(dir);
        try{
            if(const int reason=requested_stop.load()){std::cerr<<"[STOP] cancelled before start reason="<<reason<<"\n";return env->NewStringUTF("Execution cancelled before start");}
            setenv("CARS_NATIVE_CRASH",(dir+"/native-crash.txt").c_str(),1);
            unsetenv("CARS_TRACE");
            unsetenv("CARS_CPU_UNICORN");
            unsetenv("CARS_MISSING_BLOCKS");
            if(collect_missing) {
                // Keep the missing-item collector independent of per-call tracing.
                setenv("CARS_MISSING_BLOCKS",(dir+"/missing-blocks.tsv").c_str(),1);
                if(setenv("CARS_MISSING_COLLECTOR",(dir+"/missing-items.log").c_str(),1)!=0)
                    throw std::runtime_error("Cannot configure missing instruction collector");
            } else {
                unsetenv("CARS_MISSING_COLLECTOR");
            }
            std::cerr<<"[CPU] Static ARM64 AOT; PE-verified direct-context fallback (initial integer subset)\n";
            const auto graphics=utf(env,backend);
            if(graphics!="modern"&&graphics!="legacy")throw std::runtime_error("Invalid graphics backend");
            for(const char* k:{"CARS_VERIFY","CARS_VERIFY_TRIANGLE","CARS_VERIFY_INDEXED_QUAD","CARS_EXPECT_FRAMES","CARS_EXPECT_MUL"})unsetenv(k);
            // The Android scheduler owns pacing, including thermal throttling.
            if(graphics=="modern")setenv("DXVK_CONFIG","d3d9.maxFrameRate = -1",1);
            else unsetenv("DXVK_CONFIG");
            std::cerr<<"[PACE] app_cap="<<frame_cap.load()<<" eco="<<ease_cpu.load()<<" adaptive=1 thermal_cap=15\n";
            setenv("DXVK_WSI_DRIVER","Android",1);setenv("DXVK_LOG_PATH",dir.c_str(),1);
            setenv("DXVK_LOG_LEVEL","info",1);setenv("CARS_DXVK_RELAX",selection=="gen8"?"1":"0",1);
            // Separate persistent shader state cache per backend/driver.
            // Do not use the Android process working directory.
            const auto cache=dir+"/cache-"+graphics+"-"+selection;
            struct stat cache_stat{};
            const bool cache_ready=(mkdir(cache.c_str(),0700)==0||errno==EEXIST)
                &&stat(cache.c_str(),&cache_stat)==0&&S_ISDIR(cache_stat.st_mode)
                &&access(cache.c_str(),W_OK)==0;
            // Use writable private directories before loading either Vulkan or DXVK.
            unsetenv("DXVK_SHADER_CACHE_PATH");
            unsetenv("MESA_SHADER_CACHE_DIR");
            unsetenv("MESA_SHADER_CACHE_MAX_SIZE");
            if(cache_ready&&graphics=="modern"){
                const bool dx=setenv("DXVK_SHADER_CACHE_PATH",cache.c_str(),1)==0;
                const bool mesa=selection=="gen8"&&setenv("MESA_SHADER_CACHE_DIR",cache.c_str(),1)==0;
                if(mesa)setenv("MESA_SHADER_CACHE_MAX_SIZE","128M",1);
                std::cerr<<"[CACHE] configured dxvk="<<dx<<" turnip="<<mesa<<"\n";
            }
            if(graphics=="legacy"){
                if(cache_ready){
                    setenv("DXVK_STATE_CACHE_PATH",cache.c_str(),1);
                    setenv("DXVK_STATE_CACHE","1",1);
                    std::cerr<<"[CACHE] legacy state cache directory="<<cache<<"\n";
                }else{
                    setenv("DXVK_STATE_CACHE","0",1);
                    std::cerr<<"[CACHE] unavailable; legacy disk state cache disabled\n";
                }
            }else{
                unsetenv("DXVK_STATE_CACHE");unsetenv("DXVK_STATE_CACHE_PATH");
            }
            std::cerr<<"[GRAPHICS] DXVK Native Vulkan; driver="<<selection<<" experimental_quirks="<<(selection=="gen8")<<"\n";
            Library tools,vulkan,dxvk;
            if(driver.empty())vulkan.handle=dlopen("libvulkan.so",RTLD_NOW|RTLD_LOCAL);
            else if(selection=="panvk"){
                if(access("/dev/mali0",F_OK)!=0)throw std::runtime_error("PanVK requires the Mali kbase kernel device");
                vulkan.handle=dlopen((driver+"/libvulkan_panfrost.so").c_str(),RTLD_NOW|RTLD_LOCAL);
            }else{
                if(access("/dev/kgsl-3d0",F_OK)!=0)throw std::runtime_error("Turnip requires Qualcomm KGSL");
                tools.handle=dlopen((libs+"/libadrenotools.so").c_str(),RTLD_NOW|RTLD_LOCAL);
                if(!tools.handle)throw std::runtime_error(std::string("adrenotools: ")+dlerror());
                using Open=void*(*)(int,int,const char*,const char*,const char*,const char*,const char*,void**);
                auto open=tools.sym<Open>("adrenotools_open_libvulkan");
                if(!open)throw std::runtime_error("adrenotools entry point missing");
                const auto hooks=libs+"/",driver_path=driver+"/";
                vulkan.handle=open(RTLD_NOW,1,nullptr,hooks.c_str(),driver_path.c_str(),"libvulkan_freedreno.so",nullptr,nullptr);
            }
            if(!vulkan.handle)throw std::runtime_error("Selected Vulkan loader failed to load");
            auto proc=selection=="panvk"?vulkan.sym<PFN_vkGetInstanceProcAddr>("vk_icdGetInstanceProcAddr"):nullptr;
            if(!proc)proc=vulkan.sym<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr");
            if(!proc)throw std::runtime_error("vkGetInstanceProcAddr unavailable");
            cars::android::VulkanDiagnostics diagnostics(dir);
            if(!diagnostics.ready())throw std::runtime_error("Vulkan diagnostic output unavailable");
            diagnostics.probe(proc);
            if(selection=="panvk"){
                auto enumerate=reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(proc(nullptr,"vkEnumerateInstanceExtensionProperties"));
                uint32_t n=0;
                if(!enumerate||enumerate(nullptr,&n,nullptr)!=VK_SUCCESS||!n||n>4096)throw std::runtime_error("PanVK instance extension enumeration failed");
                std::vector<VkExtensionProperties> extensions(n);
                if(enumerate(nullptr,&n,extensions.data())!=VK_SUCCESS)throw std::runtime_error("PanVK extension enumeration failed");
                bool surface=false,android=false;
                for(uint32_t i=0;i<n;++i){const std::string name=extensions[i].extensionName;surface|=name=="VK_KHR_surface";android|=name=="VK_KHR_android_surface";}
                if(!surface||!android)throw std::runtime_error("PanVK package lacks Android WSI");
            }
            if(!diagnostics.checkDriverMaps(driver,selection=="panvk"?"libvulkan_panfrost.so":"libvulkan_freedreno.so"))throw std::runtime_error("Selected Vulkan driver mapping not confirmed");
            auto* native=ANativeWindow_fromSurface(env,surface);
            if(!native)throw std::runtime_error("Android surface unavailable");
            Window window(native);
            if(const int reason=window.stop_reason()){std::cerr<<"[STOP] cancelled before guest start reason="<<reason<<"\n";return env->NewStringUTF("Execution cancelled before guest start");}
            const std::string library=libs+(graphics=="legacy"?"/libdxvk_d3d9_legacy.so":"/libdxvk_d3d9.so");
            std::cerr<<"[GRAPHICS] selected backend="<<graphics<<"\n";
            dxvk.handle=dlopen(library.c_str(),RTLD_NOW|RTLD_LOCAL);
            if(!dxvk.handle)throw std::runtime_error(std::string("DXVK: ")+dlerror());
            using SetWindow=void(*)(ANativeWindow*);
            using SetVulkan=void(*)(PFN_vkGetInstanceProcAddr);
            using Count=std::uint64_t(*)();
            auto set_window=dxvk.sym<SetWindow>("dxvk_android_set_window");
            auto set_vulkan=dxvk.sym<SetVulkan>("cars_dxvk_set_vulkan_proc");
            auto count=dxvk.sym<Count>("cars_dxvk_present_count");
            if(!set_window||!set_vulkan||!count)throw std::runtime_error("DXVK Android exports missing");
            set_window(native);set_vulkan(proc);
            struct Reset {SetWindow w;SetVulkan v;~Reset(){w(nullptr);v(nullptr);}} reset{set_window,set_vulkan};
            const auto first=count();window.counter=count;window.first=first;
            std::cerr<<"[LOAD] detailed_trace=0 collector="<<bool(collect_missing)<<"\n";
            const int rc=cars::hle::run_guest(path.c_str(),library.c_str(),window);
            const auto frames=count()-first;
            std::cerr<<"[GRAPHICS] Vulkan presents="<<frames<<"\n[EXIT] "<<rc<<"\n";
            append_file(dir+"/vulkan.jsonl","VULKAN DIAGNOSTICS");
            append_file(dir+"/cars_d3d9.log","DXVK LOG");
            append_file(dir+"/d3d9.log","LEGACY DXVK LOG");
            append_file(dir+"/app_process64_d3d9.log","LEGACY DXVK PROCESS LOG");
            if(rc==86)return env->NewStringUTF("GUEST-ERROR: instrução x86 não suportada. Exporte o ZIP para diagnóstico.");
            return env->NewStringUTF(("Exit "+std::to_string(rc)+"; Vulkan frames "+std::to_string(frames)).c_str());
        }catch(const std::exception& e){
            std::cerr<<"[ERRO] "<<e.what()<<"\n";
            append_file(dir+"/vulkan.jsonl","VULKAN DIAGNOSTICS");
            append_file(dir+"/cars_d3d9.log","DXVK LOG");
            return env->NewStringUTF(e.what());
        }
    }catch(const std::exception& e){return env->NewStringUTF(e.what());}
}

extern "C" JNIEXPORT jint JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_takePeak(JNIEnv*,jobject){
    return static_cast<jint>(peak_ms.exchange(0,std::memory_order_relaxed));
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_readBytes(JNIEnv*,jobject){
    return static_cast<jlong>(bytes_read.load(std::memory_order_relaxed));
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_loadStats(JNIEnv*,jobject,jboolean report,jlong elapsed,jlong cpu){
    const auto ops=interpreted.load(), opens=pack_opens.load();
    if(report)std::fprintf(stderr,"[LOAD] frames=%llu instructions_sample=%llu decode_hits=%llu pak_opens=%llu pak_hits=%llu bytes_read=%llu elapsed_ms=%lld cpu_ms=%lld\n",
        (unsigned long long)presented_frames.load(),(unsigned long long)ops,(unsigned long long)reused.load(),
        (unsigned long long)opens,(unsigned long long)pack_hits.load(),
        (unsigned long long)bytes_read.load(),(long long)elapsed,(long long)cpu);
    return static_cast<jlong>(((ops>>20)<<32)|(opens&0xffffffffu));
}

extern "C" JNIEXPORT void JNICALL Java_org_contatg_carsrecomp_carsprobe_ProbeActivity_markPhase(JNIEnv*,jobject,jint n){cars::perf::phase.store(unsigned(n)%4);}
