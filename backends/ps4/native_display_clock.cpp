#include "native_display_clock.h"
#include "startup_load.h"
#include "native_equeue.h"
#include "native_time.h"
#include "native_diagnostics.h"
#include "native_async_log.h"
#include "diagnostics/timing_trace.h"

#ifdef _WIN32
#include <windows.h>
#endif
#include <chrono>
#include <cinttypes>
#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
class Period {
public:
    Period(std::uint64_t frequency, std::uint32_t numerator, std::uint32_t denominator)
        : frequency_(frequency), numerator_(numerator), denominator_(denominator) {
        if (!frequency || !numerator || numerator > 1000000 || !denominator || denominator > 1000000 ||
            frequency > (std::numeric_limits<std::uint64_t>::max)() / denominator ||
            frequency * denominator < numerator) { throw std::runtime_error("Invalid display clock period"); }
    }
    std::uint64_t Deadline(std::uint64_t counter) const {
        return Narrow((static_cast<unsigned __int128>(counter) * frequency_ * denominator_ + numerator_ - 1) / numerator_);
    }
    std::uint64_t Count(std::uint64_t elapsed) const {
        return Narrow(static_cast<unsigned __int128>(elapsed) * numerator_ / (frequency_ * denominator_));
    }
    std::uint64_t Relative100ns(std::uint64_t ticks) const {
        return Narrow((static_cast<unsigned __int128>(ticks) * 10000000 + frequency_ - 1) / frequency_);
    }
private:
    std::uint64_t frequency_;
    std::uint32_t numerator_, denominator_;
    static std::uint64_t Narrow(unsigned __int128 value) {
        if (value > (std::numeric_limits<std::uint64_t>::max)()) { throw std::overflow_error("Display clock overflow"); }
        return static_cast<std::uint64_t>(value);
    }
};
#ifdef _WIN32
std::uint64_t Qpc() {
    LARGE_INTEGER value{};
    if (!QueryPerformanceCounter(&value) || value.QuadPart < 0) { throw std::runtime_error("Display QPC failed"); }
    return static_cast<std::uint64_t>(value.QuadPart);
}
std::uint64_t Frequency() {
    LARGE_INTEGER value{};
    if (!QueryPerformanceFrequency(&value) || value.QuadPart <= 0) { throw std::runtime_error("Display QPC frequency failed"); }
    return static_cast<std::uint64_t>(value.QuadPart);
}
#else
std::uint64_t Qpc() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
constexpr std::uint64_t Frequency() { return 1000000000; }
#endif
constexpr int kInvalidQueue = static_cast<int>(0x8029000cu), kInvalidHandle = static_cast<int>(0x8029000bu);
}

struct NativeDisplayClock::Impl {
    struct Subscription { std::uint64_t queue, ident; };
    const std::uint64_t owner;
    const std::uint64_t frequency = Frequency();
    const bool can_boost;
    const Period normal, fast;
    Period period;
    std::uint64_t start, epoch{};
    bool boosted{};
    mutable std::mutex mutex;
    std::mutex lifecycle;
    std::condition_variable changed;
#ifdef _WIN32
    HANDLE stop{}, timer{};
#endif
    std::thread thread;
    bool closed{};
    unsigned divider = 1;
    std::uint64_t rate_revision{};
    unsigned waiters{};
    NativeVblankStatus status;
    std::uint64_t published_qpc{}, notified_clock_us{};
    std::vector<Subscription> subscriptions;

    Impl(std::uint64_t id, std::uint32_t numerator, std::uint32_t denominator)
        : owner(id), can_boost(numerator == 60 && denominator == 1), normal(frequency, numerator, denominator),
          fast(frequency, can_boost ? numerator * kt::startup_load.Multiplier() : numerator, denominator),
          period(normal), start(Qpc()) {}
    std::uint64_t Target(std::uint64_t counter) const {
        return start + period.Deadline(counter > epoch ? counter - epoch : 0);
    }
    ~Impl() {
        try { Stop(); }
        catch (...) { UnsupportedApi("native_display_clock_shutdown", 0, nullptr); }
#ifdef _WIN32
        if (timer) { CloseHandle(timer); }
        if (stop) { CloseHandle(stop); }
#endif
    }
    void Start() {
#ifdef _WIN32
        stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (!timer && GetLastError() == ERROR_INVALID_PARAMETER) {
            timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_MODIFY_STATE | SYNCHRONIZE);
        }
        if (!stop || !timer) { throw std::runtime_error("Could not create display clock wait handles"); }
#endif
        thread = std::thread([this] {
            try {
                Run();
                if (boosted) {
                    kt::startup_load.Stop();
                    SetStartupClockBoost(false);
                }
            }
            catch (const std::exception& error) {
                std::fprintf(stderr, "Display clock error: %s\n", error.what());
#ifdef _WIN32
                UnsupportedApi("native_display_clock_worker", GetLastError(), nullptr);
#else
                UnsupportedApi("native_display_clock_worker", 0, nullptr);
#endif
            }
        });
    }
    void Stop() {
        std::lock_guard lifetime(lifecycle);
        { std::lock_guard lock(mutex); closed = true; }
        changed.notify_all();
#ifdef _WIN32
        if (stop) { SetEvent(stop); }
#endif
        if (thread.joinable()) { thread.join(); }
        std::lock_guard lock(mutex);
        for (const auto& subscription : subscriptions) { (void)RemoveNativeVideoEvent(subscription.queue, subscription.ident, owner); }
        subscriptions.clear();
    }
    void Run() {
        std::uint64_t previous{};
        for (;;) {
            const bool accelerate = can_boost && kt::startup_load.Active();
            if (accelerate != boosted) {
                // Preserve outstanding flip counters across a cadence change.
                std::lock_guard lock(mutex);
                boosted = accelerate;
                SetStartupClockBoost(boosted);
                epoch = previous;
                start = Qpc();
                period = boosted ? fast : normal;
                NativeLogf("{\"event\":\"native_startup_boost\",\"enabled\":%s,\"counter\":%" PRIu64 "}\n",
                           boosted ? "true" : "false", previous);
            }
            const auto elapsed = Qpc() - start;
            const auto deadline = period.Deadline(previous + 1 - epoch);
            if (elapsed < deadline) {
#ifdef _WIN32
                const auto relative = period.Relative100ns(deadline - elapsed);
                if (relative > static_cast<std::uint64_t>((std::numeric_limits<LONGLONG>::max)())) { throw std::overflow_error("Display wait overflow"); }
                LARGE_INTEGER due{};
                due.QuadPart = -static_cast<LONGLONG>((std::max)(relative, 1ull));
                if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) { throw std::runtime_error("Display timer arm failed"); }
                const HANDLE handles[]{stop, timer};
                const auto result = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                if (result == WAIT_OBJECT_0) { return; }
                if (result != WAIT_OBJECT_0 + 1) { throw std::runtime_error("Display timer wait failed"); }
#else
                const auto target = std::chrono::time_point<std::chrono::steady_clock, std::chrono::nanoseconds>(
                    std::chrono::nanoseconds(start + deadline));
                std::unique_lock lock(mutex);
                if (changed.wait_until(lock, target, [this] { return closed; })) return;
#endif
            }
            const auto count = epoch + period.Count(Qpc() - start);
            if (count <= previous) { continue; }
            std::lock_guard lock(mutex);
            if (closed) { return; }
            status = {count, NativeProcessMicroseconds(), NativeHostTsc(), 0, 0, {}};
            for (auto iterator = subscriptions.begin(); iterator != subscriptions.end();) {
                if (iterator->ident == 7 && !EmitNativeVideoEvent(iterator->queue, 7, owner, count, status.tsc, count - previous)) { iterator = subscriptions.erase(iterator); }
                else { ++iterator; }
            }
            previous = count;
            if (kt::diagnostics::TimingTraceEnabled()) {
                published_qpc = Qpc(); notified_clock_us = kt::diagnostics::MonotonicMicroseconds();
            }
            changed.notify_all();
        }
    }
};

NativeDisplayClock::NativeDisplayClock(std::uint64_t owner, std::uint32_t numerator, std::uint32_t denominator)
    : impl_(std::make_unique<Impl>(owner, numerator, denominator)) {
    impl_->Start();
    std::printf("{\"event\":\"native_display_clock_start\",\"source\":\"software_reference\",\"numerator\":%u,\"denominator\":%u,\"owner\":%" PRIu64 "}\n", numerator, denominator, owner);
}
NativeDisplayClock::~NativeDisplayClock() = default;
void NativeDisplayClock::Stop() { impl_->Stop(); }
bool NativeDisplayClock::SetFlipRate(int rate) {
    if (rate < 0 || rate > 2) { return false; }
    std::lock_guard lock(impl_->mutex);
    if (impl_->closed) { return false; }
    impl_->divider = static_cast<unsigned>(rate + 1);
    ++impl_->rate_revision;
    impl_->changed.notify_all();
    return true;
}
std::uint64_t NativeDisplayClock::NextFlipCounter() const {
    return ReserveFlipOpportunity().counter;
}
NativeDisplayClock::FlipOpportunity NativeDisplayClock::ReserveFlipOpportunity() const {
    std::lock_guard lock(impl_->mutex);
    const FlipOpportunity opportunity{(impl_->status.count / impl_->divider + 1) * impl_->divider, impl_->rate_revision};
    if (kt::diagnostics::TimingTraceEnabled()) {
        NativeLogf("{\"event\":\"native_pacing_reserve\",\"clock_us\":%" PRIu64 ",\"qpc\":%" PRIu64 ",\"qpc_frequency\":%" PRIu64 ",\"target_qpc\":%" PRIu64 ",\"counter\":%" PRIu64 ",\"target_counter\":%" PRIu64 ",\"revision\":%" PRIu64 ",\"divider\":%u,\"thread\":%u}\n",
            kt::diagnostics::MonotonicMicroseconds(),Qpc(),impl_->frequency,impl_->Target(opportunity.counter),impl_->status.count,opportunity.counter,opportunity.revision,impl_->divider,kt::diagnostics::HostThreadId());
    }
    return opportunity;
}
bool NativeDisplayClock::WaitVblank() {
    std::unique_lock lock(impl_->mutex);
    const auto before = impl_->status.count;
    ++impl_->waiters;
    impl_->changed.wait(lock, [&] { return impl_->closed || impl_->status.count != before; });
    --impl_->waiters;
    return !impl_->closed;
}
bool NativeDisplayClock::WaitFlipOpportunity() {
    return WaitFlipOpportunity(ReserveFlipOpportunity());
}
bool NativeDisplayClock::WaitFlipOpportunity(FlipOpportunity opportunity) {
    const auto began = kt::diagnostics::TimingTraceEnabled() ? kt::diagnostics::MonotonicMicroseconds() : 0;
    std::unique_lock lock(impl_->mutex);
    const auto locked = began ? kt::diagnostics::MonotonicMicroseconds() : 0;
    while (!impl_->closed) {
        if (!opportunity.counter || opportunity.revision != impl_->rate_revision) {
            opportunity = {(impl_->status.count / impl_->divider + 1) * impl_->divider, impl_->rate_revision};
        }
        impl_->changed.wait(lock, [&] { return impl_->closed || impl_->status.count >= opportunity.counter || impl_->rate_revision != opportunity.revision; });
        if (impl_->closed) { return false; }
        if (impl_->rate_revision == opportunity.revision && impl_->status.count >= opportunity.counter) {
            if (began) {
                const auto ended = kt::diagnostics::MonotonicMicroseconds();
                const auto count = impl_->status.count, notify = impl_->notified_clock_us, published = impl_->published_qpc;
                const auto target = impl_->Target(opportunity.counter);
                lock.unlock();
                NativeLogf("{\"event\":\"native_pacing_wait\",\"began_clock_us\":%" PRIu64 ",\"locked_clock_us\":%" PRIu64 ",\"clock_us\":%" PRIu64 ",\"notified_clock_us\":%" PRIu64 ",\"published_qpc\":%" PRIu64 ",\"target_qpc\":%" PRIu64 ",\"target_counter\":%" PRIu64 ",\"completed_counter\":%" PRIu64 ",\"thread\":%u}\n",began,locked,ended,notify,published,target,opportunity.counter,count,kt::diagnostics::HostThreadId());
            }
            return true;
        }
    }
    return false;
}
NativeVblankStatus NativeDisplayClock::Snapshot() const { std::lock_guard lock(impl_->mutex); return impl_->status; }
int NativeDisplayClock::Subscribe(std::uint64_t queue, bool flip, void* user_data) {
    std::lock_guard lock(impl_->mutex);
    if (impl_->closed) { return kInvalidHandle; }
    const std::uint64_t ident = flip ? 6 : 7;
    const auto existing = std::find_if(impl_->subscriptions.begin(), impl_->subscriptions.end(), [&](const auto& subscription) { return subscription.queue == queue && subscription.ident == ident; });
    const bool duplicate = existing != impl_->subscriptions.end();
    if (!duplicate) {
        if (impl_->subscriptions.size() >= 1024) { return static_cast<int>(0x8029100cu); }
        impl_->subscriptions.reserve(impl_->subscriptions.size() + 1);
    }
    const auto result = AddNativeVideoEvent(queue, ident, impl_->owner, user_data);
    if (result) { return kInvalidQueue; }
    if (!duplicate) { impl_->subscriptions.push_back({queue, ident}); }
    return 0;
}
int NativeDisplayClock::Unsubscribe(std::uint64_t queue, bool flip) {
    std::lock_guard lock(impl_->mutex);
    const std::uint64_t ident = flip ? 6 : 7;
    const auto result = RemoveNativeVideoEvent(queue, ident, impl_->owner);
    if (result) { return kInvalidQueue; }
    std::erase_if(impl_->subscriptions, [&](const auto& item) { return item.queue == queue && item.ident == ident; });
    return 0;
}
void NativeDisplayClock::NotifyFlipCompleted(std::int64_t argument) {
    std::lock_guard lock(impl_->mutex);
    if (impl_->closed) { return; }
    for (auto iterator = impl_->subscriptions.begin(); iterator != impl_->subscriptions.end();) {
        if (iterator->ident == 6 && !EmitNativeVideoEvent(iterator->queue, 6, impl_->owner, static_cast<std::uint64_t>(argument), NativeHostTsc())) { iterator = impl_->subscriptions.erase(iterator); }
        else { ++iterator; }
    }
}

bool DisplayClockSelfTest() {
    bool passed = true;
    auto check = [&](const char* name, bool result) {
        passed &= result;
        std::printf("{\"event\":\"display_clock_self_test_case\",\"name\":\"%s\",\"passed\":%s}\n", name, result ? "true" : "false");
    };
    Period exact(10000000, 60, 1), ntsc(10000000, 60000, 1001);
    Period high_frequency(4000000000ull, 60, 1);
    check("integer_and_rational_periods", exact.Deadline(60) == 10000000 && ntsc.Deadline(60000) == 10010000000ull && high_frequency.Deadline(60) == 4000000000ull);
    check("deadline_rounding_never_advances_early", exact.Count(exact.Deadline(17) - 1) == 16 && exact.Count(exact.Deadline(17)) == 17);
    constexpr std::uint64_t year_frames = 60ull * 60 * 60 * 24 * 365;
    check("long_run_has_no_accumulated_truncation", exact.Deadline(year_frames) == 10000000ull * 60 * 60 * 24 * 365 && exact.Count(exact.Deadline(year_frames)) == year_frames);
    NativeDisplayClock clock(0x10000, 60, 1);
    const auto before = NativeProcessMicroseconds();
    const bool waited = clock.WaitVblank() && clock.WaitVblank();
    const auto status = clock.Snapshot();
    check("real_clock_wait_and_timestamp_domains", waited && status.count >= 2 && status.process_microseconds >= before && status.tsc && status.tsc != status.process_microseconds);
    const bool rate = clock.SetFlipRate(2) && clock.NextFlipCounter() % 3 == 0 && clock.WaitFlipOpportunity();
    check("flip_rate_changes_eligible_boundaries", rate && !clock.SetFlipRate(-1) && clock.SetFlipRate(0));
    const auto reserved = clock.ReserveFlipOpportunity();
    const bool reached = clock.WaitFlipOpportunity(reserved) && clock.Snapshot().count >= reserved.counter;
    check("reserved_boundary_can_complete_after_preparation_without_requesting_another", reached && clock.WaitFlipOpportunity(reserved));
    const auto old_rate = clock.ReserveFlipOpportunity();
    check("reserved_boundary_rechecks_a_changed_flip_rate", clock.SetFlipRate(2) && clock.WaitFlipOpportunity(old_rate) && clock.Snapshot().count >= old_rate.counter && clock.SetFlipRate(0));
    clock.Stop();
    check("stop_cancels_waits_and_is_idempotent", !clock.WaitVblank() && !clock.WaitFlipOpportunity() && !clock.SetFlipRate(0));
    clock.Stop();
    kt::StartupTimer elapsed;
    elapsed.Start(100);
    elapsed.Start(200);
    const auto scaled = elapsed.Adjust(300);
    elapsed.Stop(300);
    elapsed.Stop(400);
    check("startup_time_is_continuous_and_one_shot", elapsed.Adjust(50) == 50 &&
        scaled == 100 + kt::StartupTimer::normalBoost * 200 && elapsed.Adjust(300) == scaled &&
        elapsed.Adjust(1300) == scaled + 1000);
    NativeDisplayClock startup(0x10002, 60, 1);
    const auto pending = startup.ReserveFlipOpportunity();
    kt::startup_load.Configure("ketsui");
    kt::startup_load.Opened("/app0/ps4data_info.psb.m");
    const bool entered = startup.WaitFlipOpportunity(pending) && startup.WaitVblank();
    const auto during = startup.Snapshot().count;
    const auto queued = startup.ReserveFlipOpportunity();
    kt::startup_load.Stop();
    const bool resumed = startup.WaitFlipOpportunity(queued) && startup.WaitVblank();
    {
        std::lock_guard lock(startup.impl_->mutex);
        check("startup_preserves_pending_flips_and_restores_period", entered && resumed &&
            during >= pending.counter && startup.impl_->status.count >= queued.counter &&
            !startup.impl_->boosted && startup.impl_->epoch >= during &&
            startup.impl_->period.Deadline(60) == startup.impl_->frequency);
    }
    startup.Stop();
    NativeDisplayClock slow(0x10001, 1, 1);
    bool cancelled = false;
    std::thread waiter([&] { cancelled = !slow.WaitVblank(); });
    bool waiting = false;
    const auto timeout = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (std::chrono::steady_clock::now() < timeout) {
        { std::lock_guard lock(slow.impl_->mutex); waiting = slow.impl_->waiters != 0; }
        if (waiting) { break; }
        std::this_thread::yield();
    }
    slow.Stop();
    waiter.join();
    check("stop_wakes_already_blocked_waiter", waiting && cancelled && slow.Snapshot().count == 0);
    bool overflow = false;
    try { (void)exact.Deadline((std::numeric_limits<std::uint64_t>::max)()); }
    catch (const std::overflow_error&) { overflow = true; }
    check("period_overflow_is_checked", overflow);
    std::printf("{\"event\":\"display_clock_self_test\",\"passed\":%s}\n", passed ? "true" : "false");
    return passed;
}
