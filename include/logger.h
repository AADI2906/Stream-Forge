#pragma once

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>

inline std::mutex& logMutex() {
    static std::mutex mutex;
    return mutex;
}

template <typename... Fields>
void logEvent(const char* level, const char* action, const Fields&... fields) {
    const char* configured = std::getenv("STREAMFORGE_LOG_LEVEL");
    if (configured &&
        (std::strcmp(configured, "OFF") == 0 ||
         (std::strcmp(configured, "ERROR") == 0 &&
          std::strcmp(level, "ERROR") != 0))) {
        return;
    }
    std::lock_guard<std::mutex> lock(logMutex());
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    std::clog << "ts_ms="
              << std::chrono::duration_cast<std::chrono::milliseconds>(now).count()
              << " level=" << level << " action=" << action;
    (std::clog << ... << fields) << '\n';
}
