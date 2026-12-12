#pragma once

#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_set>
#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace cars::hle {
class MissingCollector {
    std::mutex mutex_;
    std::unordered_set<std::string> seen_;
    std::ofstream file_;
public:
    bool open(const char* path) {
        file_.open(path, std::ios::trunc);
        return file_.is_open();
    }

    void record(const std::string& key, const std::string& context) {
        std::lock_guard guard(mutex_);
        if (!seen_.insert(key).second) return;
        const auto line = key + " " + context;
        if (file_.is_open()) file_ << line << std::endl;
#ifdef __ANDROID__
        __android_log_write(ANDROID_LOG_WARN, "CARS_MISSING", line.c_str());
#else
        std::fprintf(stderr, "[CARS_MISSING] %s\n", line.c_str());
#endif
    }
};
}
