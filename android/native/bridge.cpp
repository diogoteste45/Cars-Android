#include "hle.hpp"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <dlfcn.h>
#include <jni.h>

#include <cstdlib>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>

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

std::string run(JNIEnv* env, jobject surface, const std::string& pe, const std::string& library) {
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
        ~Library() { dlclose(module); }
    } close_module{module};
    using SetWindow = void (*)(ANativeWindow*);
    auto set_window = reinterpret_cast<SetWindow>(dlsym(module, "dxvk_android_set_window"));
    if (!set_window) return "DXVK Native sem suporte à janela Android.";
    set_window(native);
    struct ClearWindow {
        SetWindow callback;
        ~ClearWindow() { callback(nullptr); }
    } clear_window{set_window};

    setenv("DFD_VERIFY", "1", 1);
    setenv("DFD_VERIFY_TRIANGLE", "1", 1);
    setenv("DFD_EXPECT_MUL", "2", 1);
    ErrorLog log;
    const int code = dfd::hle::run_guest(pe.c_str(), library.c_str(), window);
    const auto detail = log.buffer.str();
    __android_log_print(code == 0 ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR,
                        "DFDRecomp", "%s", detail.c_str());
    if (code == 0) return "PE32 recompilado · triângulo verificado";
    const auto last_error = detail.rfind("[ERRO]");
    return last_error == std::string::npos ? "O teste gráfico falhou. Consulte o logcat."
                                         : detail.substr(last_error);
}
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_contatg_dfdrecomp_MainActivity_runPoC(JNIEnv* env, jclass, jobject surface,
                                            jstring pe, jstring library) {
    try {
        const auto pe_path = utf8(env, pe);
        const auto lib_path = utf8(env, library);
        if (env->ExceptionCheck()) return nullptr;
        return env->NewStringUTF(run(env, surface, pe_path, lib_path).c_str());
    } catch (const std::exception& e) {
        return env->NewStringUTF(e.what());
    }
}
