#include "hle.hpp"
#include "fps_meter.hpp"
#include "vulkan_diagnostics.hpp"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <dlfcn.h>
#include <jni.h>
#include <vulkan/vulkan.h>

#include <cstdlib>
#include <fstream>
#include <unistd.h>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>

namespace {
std::mutex runtime_mutex;

struct AndroidWindow final : cars::hle::WindowBackend {
    ANativeWindow* window;
    cars::android::FpsMeter& fps;
    using PresentCount = std::uint64_t (*)();
    PresentCount count = nullptr;
    AndroidWindow(ANativeWindow* value, cars::android::FpsMeter& meter) : window(value), fps(meter) {}
    ~AndroidWindow() override { ANativeWindow_release(window); }
    void* create(const char*, int, int, int, int) override { return window; }
    void pump() override {}
    void presented() override { if (count) fps.sample(count()); }
    void destroy(void*) override {}
};

std::string utf8(JNIEnv* env, jstring value) {
    const char* text = env->GetStringUTFChars(value, nullptr);
    if (!text) return {};
    std::string result(text);
    env->ReleaseStringUTFChars(value, text);
    return result;
}

struct ErrorLog {
    std::ostringstream buffer;
    std::streambuf* previous = std::cerr.rdbuf(buffer.rdbuf());
    ~ErrorLog() { std::cerr.rdbuf(previous); }
};

std::string run(JNIEnv* env, jobject surface, jobject onFps, const std::string& pe, const std::string& library, const std::string& hooks,
                const std::string& driver, const std::string& mode, const std::string& directory) {
    cars::android::VulkanDiagnostics log(directory);
    if (!log.ready()) return "Não foi possível abrir o arquivo de diagnóstico.";
    std::ifstream command("/proc/self/cmdline");
    std::string process;
    std::getline(command, process, '\0');
    log.record("Processo", process + " PID=" + std::to_string(getpid()));
    log.record("Início", mode + " pacote=" + (driver.empty() ? "sistema" : driver));
    std::lock_guard lock(runtime_mutex);
    auto* native = ANativeWindow_fromSurface(env, surface);
    if (!native) return "Superfície indisponível.";
    cars::android::FpsMeter fps(env, onFps);
    AndroidWindow window(native, fps);

    if (setenv("DXVK_WSI_DRIVER", "Android", 1) != 0 ||
        setenv("DXVK_LOG_PATH", directory.c_str(), 1) != 0 ||
        setenv("DXVK_LOG_LEVEL", "debug", 1) != 0 ||
        setenv("CARS_DXVK_RELAX", mode == "Turnip Gen8 V36" ? "1" : "0", 1) != 0)
        return "Falha ao configurar o DXVK.";

    struct Library {
        void* module;
        ~Library() { if (module) dlclose(module); }
    };
    const auto fail = [&](const std::string& message) {
        log.record("Falha", message);
        return mode + ": " + message;
    };
    Library tools{nullptr};
    Library vulkan{nullptr};
    if (driver.empty()) {
        vulkan.module = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    } else {
        tools.module = dlopen((hooks + "/libadrenotools.so").c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!tools.module) {
            const char* error = dlerror();
            return fail(error ? error : "Falha ao carregar libadrenotools.");
        }
        using OpenVulkan = void* (*)(int, int, const char*, const char*, const char*,
                                    const char*, const char*, void**);
        auto open = reinterpret_cast<OpenVulkan>(dlsym(tools.module, "adrenotools_open_libvulkan"));
        if (!open) return fail("adrenotools_open_libvulkan indisponível.");
        const std::string hooks_dir = hooks + "/";
        const std::string driver_dir = driver + "/";
        constexpr int custom_driver = 1; // ADRENOTOOLS_DRIVER_CUSTOM
        vulkan.module = open(RTLD_NOW, custom_driver, nullptr, hooks_dir.c_str(),
                             driver_dir.c_str(), "libvulkan_freedreno.so", nullptr, nullptr);
    }
    if (!vulkan.module) {
        const char* error = dlerror();
        return fail(error ? error : "Falha ao abrir o loader Vulkan.");
    }
    auto proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(vulkan.module, "vkGetInstanceProcAddr"));
    if (!proc) return fail("vkGetInstanceProcAddr indisponível.");
    log.probe(proc);
    if (!log.checkDriverMaps(driver)) return fail("Isolamento do driver não confirmado. Consulte o diagnóstico.");
    log.record("Inicialização", "Abrindo DXVK Native");
    void* module = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!module) {
        const char* reason = dlerror();
        return fail(std::string("Falha ao carregar DXVK Native. ") + (reason ? reason : ""));
    }
    Library close_module{module};
    window.count = reinterpret_cast<AndroidWindow::PresentCount>(dlsym(module, "cars_dxvk_present_count"));
    if (!window.count) return fail("DXVK Native sem o contador Vulkan de quadros.");
    const auto firstPresent = window.count();
    using SetWindow = void (*)(ANativeWindow*);
    auto set_window = reinterpret_cast<SetWindow>(dlsym(module, "dxvk_android_set_window"));
    if (!set_window) return fail("DXVK Native sem suporte à janela Android.");
    set_window(native);
    struct ClearWindow {
        SetWindow callback;
        ~ClearWindow() { callback(nullptr); }
    } clear_window{set_window};

    using SetVulkan = void (*)(PFN_vkGetInstanceProcAddr);
    auto set_vulkan = reinterpret_cast<SetVulkan>(dlsym(module, "cars_dxvk_set_vulkan_proc"));
    using SetTerminateLog = void (*)(const char*);
    auto set_terminate = reinterpret_cast<SetTerminateLog>(dlsym(module, "cars_dxvk_set_terminate_log"));
    if (!set_vulkan || !set_terminate) return fail("DXVK Native sem suporte ao diagnóstico Vulkan.");
    set_vulkan(proc);
    set_terminate((directory + "/terminate.log").c_str());
    struct Reset {
        SetVulkan vulkan;
        SetTerminateLog terminate;
        ~Reset() { terminate(nullptr); vulkan(nullptr); }
    } reset{set_vulkan, set_terminate};

    setenv("CARS_VERIFY", "1", 1);
    const bool indexed = pe.find("/quad-indexado-") != std::string::npos;
    if (indexed) {
        unsetenv("CARS_VERIFY_TRIANGLE");
        setenv("CARS_VERIFY_INDEXED_QUAD", "1", 1);
    } else {
        unsetenv("CARS_VERIFY_INDEXED_QUAD");
        setenv("CARS_VERIFY_TRIANGLE", "1", 1);
    }
    setenv("CARS_EXPECT_MUL", "2", 1);
    setenv("CARS_EXPECT_FRAMES", "90", 1);
    ErrorLog capture;
    const int code = cars::hle::run_guest(pe.c_str(), library.c_str(), window);
    const std::string detail = capture.buffer.str();
    const std::string gpu_reason = log.readDxvkLog(directory + "/cars_d3d9.log");
    log.record("Execução", "código=" + std::to_string(code) + "\n" + detail);
    __android_log_print(code == 0 ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR,
                        "CarsRecomp", "%s (código %d): %s", mode.c_str(), code, detail.c_str());
    const auto presented = window.count() - firstPresent;
    log.record("Apresentações Vulkan", std::to_string(presented));
    if (code == 0 && presented != 90)
        return fail("Vulkan apresentou " + std::to_string(presented) + " de 90 quadros.");
    if (code == 0) {
        log.record("Resultado", "OK driver=" + mode + " frames=90 verificados=90");
        return mode + (indexed ? " · quad indexado verificado" : " · triângulo verificado");
    }
    if (!gpu_reason.empty() && detail.find("Direct3DCreate9 retornou nulo") != std::string::npos)
        return fail(gpu_reason);
    const auto last_error = detail.rfind("[ERRO]");
    return fail(last_error == std::string::npos
        ? "Teste incompleto. Consulte o diagnóstico." : detail.substr(last_error));
}
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_contatg_carsrecomp_MainActivity_runPoC(JNIEnv* env, jclass, jobject surface,
                                            jstring pe, jstring library, jstring hooks,
                                            jstring driver, jstring mode, jstring directory, jobject onFps) {
    try {
        const auto pe_path = utf8(env, pe);
        const auto lib_path = utf8(env, library);
        const auto hooks_path = utf8(env, hooks);
        const auto driver_path = utf8(env, driver);
        const auto mode_name = utf8(env, mode);
        const auto diag_path = utf8(env, directory);
        if (env->ExceptionCheck()) return nullptr;
        return env->NewStringUTF(run(env, surface, onFps, pe_path, lib_path, hooks_path,
                                    driver_path, mode_name, diag_path).c_str());
    } catch (const std::exception& e) {
        return env->NewStringUTF(e.what());
    } catch (...) {
        return env->NewStringUTF("Exceção nativa desconhecida. Consulte o diagnóstico.");
    }
}
