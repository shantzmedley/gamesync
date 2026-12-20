#pragma once

#ifdef MARIO_ENABLE_RUNTIME_LOGGING
#include <chrono>
#include <cstdio>

namespace mario::diagnostics {

inline double elapsedSeconds() noexcept {
    using Clock = std::chrono::steady_clock;
    static const auto start = Clock::now();
    return std::chrono::duration<double>(Clock::now() - start).count();
}

template <typename... Args> void log(const char* format, const Args&... args) noexcept {
    std::fprintf(stderr, format, elapsedSeconds(), args...);
    std::fputc('\n', stderr);
}

} // namespace mario::diagnostics

#define MARIO_RUNTIME_LOG(category, ...) ::mario::diagnostics::log("[mario +%.3fs][" category "] " __VA_ARGS__)
#else
#define MARIO_RUNTIME_LOG(...) ((void)0)
#endif
