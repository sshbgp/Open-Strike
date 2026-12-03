#include "engine/core/log.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace ose::log {
namespace {

std::mutex g_mutex;
Level g_min_level = Level::info;
Sink g_sink;

[[nodiscard]] const char* level_tag(Level level) {
    switch (level) {
    case Level::trace:
        return "TRACE";
    case Level::debug:
        return "DEBUG";
    case Level::info:
        return "INFO ";
    case Level::warn:
        return "WARN ";
    case Level::error:
        return "ERROR";
    }
    return "?????";
}

} // namespace

void set_min_level(Level level) {
    std::lock_guard lock(g_mutex);
    g_min_level = level;
}

Level min_level() {
    std::lock_guard lock(g_mutex);
    return g_min_level;
}

void set_sink(Sink sink) {
    std::lock_guard lock(g_mutex);
    g_sink = std::move(sink);
}

void write(Level level, std::string_view message) {
    Sink sink;
    {
        std::lock_guard lock(g_mutex);
        if (static_cast<int>(level) < static_cast<int>(g_min_level)) {
            return;
        }
        sink = g_sink;
    }

    const auto now = std::chrono::system_clock::now();
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    const auto time = std::chrono::system_clock::to_time_t(now);

    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &time);
#else
    localtime_r(&time, &tm);
#endif

    std::array<char, 16> stamp{};
    std::snprintf(stamp.data(), stamp.size(), "%02d:%02d:%02d.%03d", tm.tm_hour, tm.tm_min,
                  tm.tm_sec, static_cast<int>(ms.count()));

    std::fprintf(stderr, "[%s] [%s] %.*s\n", stamp.data(), level_tag(level),
                 static_cast<int>(message.size()), message.data());
    std::fflush(stderr);

    if (sink) {
        sink(level, message);
    }
}

} // namespace ose::log
