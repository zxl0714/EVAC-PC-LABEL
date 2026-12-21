#include "native_time.h"
#include "startup_load.h"
#include "native_diagnostics.h"
#include "native_host_timing.h"

#include <cinttypes>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <intrin.h>
#else
#include <cpuid.h>
#include <x86intrin.h>
#include <ctime>
#include <fstream>
#include <string>
#endif

#include <cstdio>
#include <atomic>
#include <limits>
#include <stdexcept>
#include <algorithm>
#include <array>

#define KT_SYSV __attribute__((sysv_abi))

namespace {
std::uint64_t MonotonicTicks();
struct Clock {
    std::uint64_t frequency, start, tsc_start;
    Clock() {
#ifdef _WIN32
        LARGE_INTEGER frequency_value{}, start_value{};
        if (!QueryPerformanceFrequency(&frequency_value) || frequency_value.QuadPart <= 0 ||
            static_cast<std::uint64_t>(frequency_value.QuadPart) >
                (std::numeric_limits<std::uint64_t>::max)() / 1000000 ||
            !QueryPerformanceCounter(&start_value) || start_value.QuadPart < 0) {
            throw std::runtime_error("Cannot initialize the monotonic process clock");
        }
        frequency = static_cast<std::uint64_t>(frequency_value.QuadPart);
        start = static_cast<std::uint64_t>(start_value.QuadPart);
#else
        frequency = 1000000000;
        start = MonotonicTicks();
#endif
        tsc_start = NativeHostTsc();
    }
};
Clock& ProcessClock() { static Clock clock; return clock; }

std::uint64_t MonotonicTicks() {
#ifdef _WIN32
    LARGE_INTEGER value{};
    if (!QueryPerformanceCounter(&value) || value.QuadPart < 0) {
        UnsupportedApi("native_counter_qpc_failure", GetLastError(), __builtin_return_address(0));
    }
    return static_cast<std::uint64_t>(value.QuadPart);
#else
    timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) UnsupportedApi("native_counter_monotonic_failure", errno, __builtin_return_address(0));
    return static_cast<std::uint64_t>(now.tv_sec) * 1000000000 + now.tv_nsec;
#endif
}
struct TscPoint { std::uint64_t tsc, qpc, bracket; };
TscPoint MeasureTscPoint() {
    const auto before = MonotonicTicks();
    const auto tsc = NativeHostTsc();
    const auto after = MonotonicTicks();
    if (after < before) { UnsupportedApi("native_counter_qpc_reversed", 0, __builtin_return_address(0)); }
    return {tsc, before + (after - before) / 2, after - before};
}
std::uint64_t ScaleCounter(std::uint64_t value, std::uint64_t numerator, std::uint64_t denominator) {
    if (!denominator) { UnsupportedApi("native_counter_zero_frequency", 0, __builtin_return_address(0)); }
    const auto result = static_cast<__uint128_t>(value) * numerator / denominator;
    if (result > UINT64_MAX) { UnsupportedApi("native_counter_scale_overflow", 0, __builtin_return_address(0)); }
    return static_cast<std::uint64_t>(result);
}
const char* HostTscDomain() {
#ifdef _WIN32
    int registers[4]{};
    __cpuid(registers, static_cast<int>(0x80000000u));
    if (static_cast<unsigned>(registers[0]) >= 0x80000007u) {
        __cpuid(registers, static_cast<int>(0x80000007u));
        if (registers[3] & (1u << 8)) return "host_invariant_tsc";
    }
#else
    unsigned eax{}, ebx{}, ecx{}, edx{};
    if (__get_cpuid(0x80000007u, &eax, &ebx, &ecx, &edx) && (edx & (1u << 8)))
        return "host_invariant_tsc";
    // A hypervisor can mask the invariant flag while Linux still offers the raw TSC.
    // The guest also executes RDTSC directly, so a different counter cannot substitute.
    if (__get_cpuid(1, &eax, &ebx, &ecx, &edx) && (ecx & (1u << 31))) {
        std::ifstream clocks("/sys/devices/system/clocksource/clocksource0/available_clocksource");
        for (std::string clock; clocks >> clock;)
            if (clock == "tsc") return "linux_clocksource_tsc";
    }
#endif
    return nullptr;
}
struct TscClock {
    std::uint64_t frequency{}, spread_ppm{};
    TscClock() {
        const char* domain = HostTscDomain();
        if (!domain) UnsupportedApi("native_invariant_tsc_unavailable", 0, nullptr);
        const auto qpc_frequency = ProcessClock().frequency;
        std::array<std::uint64_t, 3> samples{};
        unsigned accepted = 0;
        for (unsigned attempt = 0; attempt < 9 && accepted < samples.size(); ++attempt) {
            const auto first = MeasureTscPoint();
            std::this_thread::sleep_for(std::chrono::milliseconds(16)); // Measure actual elapsed QPC time, not the requested sleep.
            const auto last = MeasureTscPoint();
            if (last.tsc <= first.tsc || last.qpc <= first.qpc ||
                first.bracket > qpc_frequency / 2000 || last.bracket > qpc_frequency / 2000) { continue; }
            const auto estimate = ScaleCounter(last.tsc - first.tsc, qpc_frequency, last.qpc - first.qpc);
            if (estimate < 1000000 || estimate > 100000000000ull) { continue; }
            samples[accepted++] = estimate;
        }
        if (accepted != samples.size()) { UnsupportedApi("native_tsc_calibration_failed", accepted, nullptr); }
        std::sort(samples.begin(), samples.end()); frequency = samples[1];
        spread_ppm = ScaleCounter(samples[2] - samples[0], 1000000, frequency);
        if (spread_ppm > 10000) { UnsupportedApi("native_tsc_calibration_unstable", spread_ppm, nullptr); }
        std::printf("{\"event\":\"native_counter_clock\",\"domain\":\"%s\","
                    "\"frequency_hz\":%" PRIu64 ",\"qpc_frequency_hz\":%" PRIu64 ",\"sample_spread_ppm\":%" PRIu64 ","
                    "\"frequency_method\":\"qpc_calibrated_median3\",\"frequency_is_estimate\":true}\n",
                    domain, frequency, qpc_frequency, spread_ppm);
    }
};
const TscClock& ProcessTscClock() { static TscClock clock; return clock; }
std::uint64_t KT_SYSV ProcessCounter() {
    const auto& process = ProcessClock(); (void)ProcessTscClock();
    const auto current = NativeHostTsc();
    if (current < process.tsc_start) { UnsupportedApi("native_process_tsc_reversed", 0, __builtin_return_address(0)); }
    static std::atomic_flag traced = ATOMIC_FLAG_INIT;
    if (!traced.test_and_set()) { TraceNativeApi("sceKernelGetProcessTimeCounter", current - process.tsc_start, __builtin_return_address(0)); }
    return current - process.tsc_start;
}
std::uint64_t KT_SYSV CounterFrequency() { return ProcessTscClock().frequency; }
std::uint64_t KT_SYSV ReadTsc() { (void)ProcessTscClock(); return NativeHostTsc(); }

std::uint64_t ReadMicroseconds() {
    const auto& clock = ProcessClock();
    const auto now = MonotonicTicks();
    if (now < clock.start) UnsupportedApi("native_monotonic_clock_failure", 0, __builtin_return_address(0));
    const auto delta = now - clock.start;
    return (delta / clock.frequency) * 1000000 + (delta % clock.frequency) * 1000000 / clock.frequency;
}
kt::StartupTimer startupTimer;
std::uint64_t KT_SYSV ProcessMicroseconds() {
    const auto microseconds = NativeProcessMicroseconds();
    static std::atomic_flag traced = ATOMIC_FLAG_INIT;
    if (!traced.test_and_set()) {
        TraceNativeApi("sceKernelGetProcessTime", microseconds, __builtin_return_address(0));
    }
    return microseconds;
}

int KT_SYSV MicrosecondSleep(unsigned duration) {
    NativeHostOperationScope timing("sceKernelUsleep", "sleep", duration, __builtin_return_address(0));
    if (!duration) { std::this_thread::yield(); return 0; }
#ifdef _WIN32
    auto timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!timer && GetLastError() == ERROR_INVALID_PARAMETER) {
        timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_MODIFY_STATE | SYNCHRONIZE);
    }
    if (!timer) { return static_cast<int>(0x8002000cu); }
    LARGE_INTEGER due{};
    due.QuadPart = -static_cast<LONGLONG>(duration) * 10; // relative 100 ns units
    int error = 0;
    if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) || WaitForSingleObject(timer, INFINITE) != WAIT_OBJECT_0) {
        error = static_cast<int>(0x80020016u);
    }
    CloseHandle(timer);
    return error;
#else
    std::this_thread::sleep_for(std::chrono::microseconds(duration));
    return 0;
#endif
}
} // namespace

void InitializeNativeTime() { (void)ProcessClock(); }
void SetStartupClockBoost(bool enabled) {
    if (enabled) startupTimer.Start(ReadMicroseconds());
    else startupTimer.Stop(ReadMicroseconds());
}
std::uint64_t NativeProcessMicroseconds() {
    return startupTimer.Adjust(ReadMicroseconds(), kt::startup_load.Multiplier());
}
std::uint64_t NativeHostTsc() {
    // ABI timestamp only, not the scheduling clock and not QPC ticks. A guest
    // TSC frequency contract is still separate from this raw host counter.
    _mm_lfence();
    const auto value = __rdtsc();
    _mm_lfence();
    return value;
}

std::uint64_t ResolveTimeImport(std::string_view identifier) {
    const auto hash = identifier.substr(0, identifier.find('#'));
    if (hash == "4J2sUJmuHZQ") { return reinterpret_cast<std::uint64_t>(&ProcessMicroseconds); }
    if (hash == "1jfXLRVzisc") { return reinterpret_cast<std::uint64_t>(&MicrosecondSleep); }
    if (hash == "fgxnMeTNUtY") { return reinterpret_cast<std::uint64_t>(&ProcessCounter); }
    if (hash == "BNowx2l588E" || hash == "1j3S3n-tTW4") { return reinterpret_cast<std::uint64_t>(&CounterFrequency); }
    if (hash == "-2IRUCO--PM") { return reinterpret_cast<std::uint64_t>(&ReadTsc); }
    return 0;
}

bool TimeSelfTest() {
    InitializeNativeTime();
    const auto start = ProcessMicroseconds();
    bool monotonic = true;
    auto previous = start;
    for (unsigned i = 0; i < 10000; ++i) {
        const auto current = ProcessMicroseconds();
        monotonic &= current >= previous;
        previous = current;
    }
    const auto before = ProcessMicroseconds();
    const auto error = MicrosecondSleep(20000);
    const auto elapsed = ProcessMicroseconds() - before;
    const auto frequency = CounterFrequency();
    const auto counter_start = ProcessCounter(), tsc_start = ReadTsc();
    const auto qpc_start = MonotonicTicks();
    const auto slept = MicrosecondSleep(30000);
    const auto qpc_end = MonotonicTicks();
    const auto counter_end = ProcessCounter(), tsc_end = ReadTsc();
    const auto qpc_us = ScaleCounter(qpc_end - qpc_start, 1000000, ProcessClock().frequency);
    const auto counter_us = ScaleCounter(counter_end - counter_start, 1000000, frequency);
    const auto tsc_us = ScaleCounter(tsc_end - tsc_start, 1000000, frequency);
    const auto difference = [](std::uint64_t a, std::uint64_t b) { return a > b ? a - b : b - a; };
    const bool counter_valid = !slept && frequency > 1000000 && counter_end > counter_start && tsc_end > tsc_start &&
        qpc_us >= 30000 && difference(counter_us, qpc_us) < qpc_us / 50 + 1000 && difference(tsc_us, qpc_us) < qpc_us / 50 + 1000 &&
        tsc_start >= counter_start && tsc_end >= counter_end &&
        ScaleCounter((1ull << 48) + 19, 7, 7) == (1ull << 48) + 19 &&
        ScaleCounter(UINT64_MAX, UINT64_MAX, UINT64_MAX) == UINT64_MAX;
    const bool passed = monotonic && !error && elapsed >= 20000 && MicrosecondSleep(0) == 0 && counter_valid;
    std::printf("{\"event\":\"time_self_test\",\"monotonic\":%s,\"requested_us\":20000,"
                "\"elapsed_us\":%" PRIu64 ",\"counter_frequency_hz\":%" PRIu64 ",\"counter_us\":%" PRIu64 ",\"raw_tsc_us\":%" PRIu64 ","
                "\"qpc_us\":%" PRIu64 ",\"counter_valid\":%s,\"passed\":%s}\n", monotonic ? "true" : "false", elapsed,
                frequency, counter_us, tsc_us, qpc_us, counter_valid ? "true" : "false", passed ? "true" : "false");
    return passed;
}
