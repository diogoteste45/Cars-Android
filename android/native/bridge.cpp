#include "hle.hpp"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <dlfcn.h>
#include <jni.h>
#include <vulkan/vulkan.h>

#include <cstdlib>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>

namespace {
std::mutex runtime_mutex;

struct AndroidWindow final : dfd::hle::WindowBackend {
    ANativeWindow* window;
    explicit AndroidWindow(ANativeWindow* value) : window(value) {}
    ~AndroidWindow() override { ANativeWindow_release(window); }
    void* create(const char*, int, int, int, int) override { return window; }
    void pump() override {}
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

std::string run(JNIEnv* env, jobject surface, const std::string& pe, const std::string& library, const std::string& hooks,
                const std::string& driver, const std::string& mode) {
    std::lock_guard lock(runtime_mutex);
    auto* native = ANativeWindow_fromSurface(env, surface);
    if (!native) return "Superfície indisponível.";
    AndroidWindow window(native);

    if (setenv("DXVK_WSI_DRIVER", "Android", 1) != 0)
        return "Falha ao configurar a superfície do DXVK.";
    void* module = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!module) {
        const char* reason = dlerror();
        return std::string("Falha ao carregar DXVK Native. ") + (reason ? reason : "");
    }
    struct Library {
        void* module;
        ~Library() { if (module) dlclose(module); }
    } close_module{module};
    using SetWindow = void (*)(ANativeWindow*);
    auto set_window = reinterpret_cast<SetWindow>(dlsym(module, "dxvk_android_set_window"));
    if (!set_window) return "DXVK Native sem suporte à janela Android.";
    set_window(native);
    struct ClearWindow {
        SetWindow callback;
        ~ClearWindow() { callback(nullptr); }
    } clear_window{set_window};

    using SetVulkan = void (*)(PFN_vkGetInstanceProcAddr);
    auto set_vulkan = reinterpret_cast<SetVulkan>(dlsym(module, "dfd_dxvk_set_vulkan_proc"));
    if (!set_vulkan) return "DXVK Native sem suporte à seleção Vulkan.";

    auto attempt = [&](PFN_vkGetInstanceProcAddr proc, const char* label) {
        set_vulkan(proc);
        struct ResetVulkan {
            SetVulkan callback;
            ~ResetVulkan() { callback(nullptr); }
        } reset{set_vulkan};
        ErrorLog log;
        const int code = dfd::hle::run_guest(pe.c_str(), library.c_str(), window);
        const std::string detail = log.buffer.str();
        __android_log_print(code == 0 ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR,
                            "DFDRecomp", "%s (código %d): %s", label, code, detail.c_str());
        return std::pair{code, detail};
    };

    setenv("DFD_VERIFY", "1", 1);
    setenv("DFD_VERIFY_TRIANGLE", "1", 1);
    setenv("DFD_EXPECT_MUL", "2", 1);
    std::string turnip_error;
    if (!driver.empty()) {
        Library tools{dlopen((hooks + "/libadrenotools.so").c_str(), RTLD_NOW | RTLD_LOCAL)};
        using OpenVulkan = void* (*)(int, int, const char*, const char*, const char*,
                                    const char*, const char*, void**);
        auto open = tools.module ? reinterpret_cast<OpenVulkan>(
            dlsym(tools.module, "adrenotools_open_libvulkan")) : nullptr;
        const std::string hooks_dir = hooks + "/";
        const std::string driver_dir = driver + "/";
        constexpr int custom_driver = 1; // ADRENOTOOLS_DRIVER_CUSTOM
        Library vulkan{open ? open(RTLD_NOW, custom_driver, nullptr, hooks_dir.c_str(),
                                   driver_dir.c_str(), "libvulkan_freedreno.so", nullptr, nullptr)
                            : nullptr};
        auto proc = vulkan.module ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(
            dlsym(vulkan.module, "vkGetInstanceProcAddr")) : nullptr;
        if (proc) {
            const auto [code, detail] = attempt(proc, mode.c_str());
            if (code == 0) return mode + " · triângulo verificado";
            turnip_error = mode + " falhou. ";
        } else turnip_error = "Falha ao carregar " + mode + ". ";
        __android_log_print(ANDROID_LOG_WARN, "DFDRecomp", "%sTentando o Vulkan do sistema.",
                            turnip_error.c_str());
    }

    const auto [code, detail] = attempt(nullptr, "Vulkan do sistema");
    if (code == 0) return turnip_error + "Vulkan do sistema · triângulo verificado";
    const auto last_error = detail.rfind("[ERRO]");
    return turnip_error + "Vulkan do sistema falhou. " +
           (last_error == std::string::npos ? "Consulte o logcat." : detail.substr(last_error));
}
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_contatg_dfdrecomp_MainActivity_runPoC(JNIEnv* env, jclass, jobject surface,
                                            jstring pe, jstring library, jstring hooks,
                                            jstring driver, jstring mode) {
    try {
        const auto pe_path = utf8(env, pe);
        const auto lib_path = utf8(env, library);
        const auto hooks_path = utf8(env, hooks);
        const auto driver_path = utf8(env, driver);
        const auto mode_name = utf8(env, mode);
        if (env->ExceptionCheck()) return nullptr;
        return env->NewStringUTF(run(env, surface, pe_path, lib_path, hooks_path,
                                    driver_path, mode_name).c_str());
    } catch (const std::exception& e) {
        return env->NewStringUTF(e.what());
    }
}
