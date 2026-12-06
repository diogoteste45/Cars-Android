#pragma once

#include <chrono>
#include <cstdint>
#include <jni.h>

namespace cars::android {
class FpsMeter {
public:
    FpsMeter(JNIEnv* env, jobject callback) : env_(env), callback_(callback) {
        if (callback_) {
            jclass type = env_->GetObjectClass(callback_);
            if (type) {
                accept_ = env_->GetMethodID(type, "accept", "(D)V");
                env_->DeleteLocalRef(type);
            }
        }
    }

    void sample(std::uint64_t total) {
        if (!accept_ || env_->ExceptionCheck()) return;
        const auto now = Clock::now();
        if (!started_) {
            started_ = true;
            last_ = now;
            count_ = total;
            return;
        }
        const std::chrono::duration<double> elapsed = now - last_;
        if (elapsed.count() < 0.5) return;
        if (total >= count_)
            env_->CallVoidMethod(callback_, accept_, double(total - count_) / elapsed.count());
        last_ = now;
        count_ = total;
    }

private:
    using Clock = std::chrono::steady_clock;
    JNIEnv* env_;
    jobject callback_;
    jmethodID accept_ = nullptr;
    bool started_ = false;
    Clock::time_point last_{};
    std::uint64_t count_ = 0;
};
}
