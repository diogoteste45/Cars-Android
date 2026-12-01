#include "hle.hpp"
#include "../fps_meter.hpp"
#include "software_d3d9.hpp"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <sstream>

namespace {
std::mutex run_mutex;

struct Window final : cars::hle::WindowBackend {
    ANativeWindow* native;
    cars::android::FpsMeter& fps;
    std::uint64_t frames = 0;
    Window(ANativeWindow* value, cars::android::FpsMeter& meter) : native(value), fps(meter) {}
    ~Window() override { ANativeWindow_release(native); }
    void* create(const char*, int, int, int, int) override { return native; }
    void pump() override {}
    void presented() override { fps.sample(++frames); }
    void destroy(void*) override {}
};

bool post(const std::uint32_t* src, unsigned width, unsigned height, void* context) {
    auto* window = static_cast<ANativeWindow*>(context);
    ANativeWindow_Buffer dst{};
    if (ANativeWindow_lock(window, &dst, nullptr) != 0) return false;
    if (dst.width != int(width) || dst.height != int(height) ||
        dst.format != WINDOW_FORMAT_RGBA_8888 || !dst.bits || dst.stride < dst.width) {
        ANativeWindow_unlockAndPost(window);
        return false;
    }
    for (unsigned y = 0; y < height; ++y) {
        auto* row = static_cast<std::uint8_t*>(dst.bits) + std::size_t(y) * dst.stride * 4;
        for (unsigned x = 0; x < width; ++x) {
            const auto color = src[y * width + x];
            row[4*x] = color >> 16;
            row[4*x+1] = color >> 8;
            row[4*x+2] = color;
            row[4*x+3] = 255;
        }
    }
    return ANativeWindow_unlockAndPost(window) == 0;
}

std::string run(ANativeWindow* native, const std::string& path, cars::android::FpsMeter& fps) {
    Window window(native, fps);
    if (ANativeWindow_setBuffersGeometry(native, 640, 480, WINDOW_FORMAT_RGBA_8888) != 0)
        return "CPU: falha ao configurar o buffer da tela.";
    cars::software::set_present(post, native);
    struct ClearPresent {
        ~ClearPresent() { cars::software::set_present(nullptr, nullptr); }
    } reset;
    setenv("CARS_VERIFY", "1", 1);
    setenv("CARS_VERIFY_TRIANGLE", "1", 1);
    setenv("CARS_EXPECT_MUL", "2", 1);
    std::ostringstream details;
    struct Restore {
        std::streambuf* old;
        ~Restore() { std::cerr.rdbuf(old); }
    } restore{std::cerr.rdbuf(details.rdbuf())};
    const int code = cars::hle::run_guest(path.c_str(), "", window);
    const std::string log = details.str();
    __android_log_print(code == 0 ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR,
                        "CarsRecomp", "CPU (código %d): %s", code, log.c_str());
    if (code == 0) return "CPU · triângulo verificado";
    const auto error = log.rfind("[ERRO]");
    return error == std::string::npos ? "CPU: o teste não completou. Consulte o logcat."
                                     : "CPU: " + log.substr(error);
}
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_contatg_carsrecomp_MainActivity_runSoftware(JNIEnv* env, jclass, jobject surface, jstring pe, jobject onFps) {
    try {
        std::lock_guard lock(run_mutex);
        const char* path = env->GetStringUTFChars(pe, nullptr);
        if (!path) return nullptr;
        const std::string filename(path);
        env->ReleaseStringUTFChars(pe, path);
        auto* window = ANativeWindow_fromSurface(env, surface);
        if (!window) return env->NewStringUTF("CPU: superfície indisponível.");
        cars::android::FpsMeter fps(env, onFps);
        return env->NewStringUTF(run(window, filename, fps).c_str());
    } catch (const std::exception& error) {
        return env->NewStringUTF(error.what());
    }
}
