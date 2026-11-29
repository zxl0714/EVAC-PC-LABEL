#pragma once
#include "host_error_state.h"
#include <cstdlib>
#include <string_view>
#ifndef _WIN32
#include <time.h>
#include <unistd.h>
#endif
#include <cstdint>
#include "monotonic_clock.h"

namespace kt::diagnostics {
// Startup-only, opt-in diagnostic session. No persisted player setting.
inline bool TimingTraceEnabled() noexcept {
    static const bool enabled = [] {
        PreserveHostErrors preserve;
#ifdef _WIN32
        wchar_t value[8]{};
        const bool result = GetEnvironmentVariableW(L"EVAC_PS4_TIMING_TRACE", value, 8) == 1 && value[0] == L'1';
        return result;
#else
        const auto* value = std::getenv("EVAC_PS4_TIMING_TRACE");
        return value && std::string_view(value) == "1";
#endif
    }();
    return enabled;
}
inline std::uint64_t ThreadCpu100ns() noexcept {
    PreserveHostErrors preserve;
#ifdef _WIN32
    FILETIME created{}, exited{}, kernel{}, user{};
    const bool okay = GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user) != FALSE;
    return okay ? (std::uint64_t(kernel.dwHighDateTime) << 32 | kernel.dwLowDateTime) +
           (std::uint64_t(user.dwHighDateTime) << 32 | user.dwLowDateTime) : 0;
#else
    timespec time{};
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0
        ? static_cast<std::uint64_t>(time.tv_sec) * 10000000 + time.tv_nsec / 100 : 0;
#endif
}
inline unsigned HostThreadId() noexcept {
#ifdef _WIN32
    return GetCurrentThreadId();
#else
    return static_cast<unsigned>(gettid());
#endif
}
}
