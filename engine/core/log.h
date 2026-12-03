#pragma once

#include <format>
#include <string_view>
#include <utility>

namespace ose::log {

enum class Level {
    trace = 0,
    debug,
    info,
    warn,
    error,
};

void set_min_level(Level level);
[[nodiscard]] Level min_level();

// Thread-safe; writes one line to stderr with a timestamp and level tag.
void write(Level level, std::string_view message);

template <typename... Args> void trace(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::trace, std::format(fmt, std::forward<Args>(args)...));
}

template <typename... Args> void debug(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::debug, std::format(fmt, std::forward<Args>(args)...));
}

template <typename... Args> void info(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::info, std::format(fmt, std::forward<Args>(args)...));
}

template <typename... Args> void warn(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::warn, std::format(fmt, std::forward<Args>(args)...));
}

template <typename... Args> void error(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::error, std::format(fmt, std::forward<Args>(args)...));
}

} // namespace ose::log
