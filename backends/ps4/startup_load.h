#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string_view>
#include <span>

namespace kt {
// Scale only the initial interval. Keep the elapsed bonus after loading so
// timestamps remain monotonic and all subsequent deltas are real time.
class StartupTimer {
    std::atomic<std::uint64_t> begin{}, end{};
public:
    static constexpr unsigned normalBoost = 8;
    static constexpr std::int64_t limit_ms = 15000;

    void Start(std::uint64_t us) noexcept {
        std::uint64_t unset{};
        begin.compare_exchange_strong(unset, us);
    }
    void Stop(std::uint64_t us) noexcept {
        std::uint64_t unset{};
        end.compare_exchange_strong(unset, us);
    }
    std::uint64_t Adjust(std::uint64_t us, unsigned multiplier = normalBoost) const noexcept {
        const auto start = begin.load();
        if (!start || us <= start) return us;
        const auto stop = end.load();
        const auto until = stop && stop < us ? stop : us;
        if (until <= start) return us;
        constexpr std::uint64_t limit = limit_ms * 1000;
        const auto duration = until - start;
        return us + (multiplier - 1) * (duration < limit ? duration : limit);
    }
};

// One startup per game process. Only the initial M2 resource stream is paced
// faster. Mount calls are serialized by native_storage's gate. Only extend
// through known read-only prefixes, ending before the final slot or any
// discrepancy. Never change which files are requested or synthesize results.
class StartupLoad {
    enum class Phase { Off, Armed, Loading, SystemRead };
    std::atomic<Phase> phase{Phase::Off};
    std::span<const std::string_view> remaining;
    unsigned multiplier = StartupTimer::normalBoost;
    std::atomic<std::int64_t> slotDeadline{};
    std::atomic<std::int64_t> began{}, last{};
public:
    static std::int64_t Now() noexcept {
        using namespace std::chrono;
        return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    }
    unsigned Multiplier() const noexcept { return multiplier; }
    void Configure(std::string_view game) noexcept {
        static constexpr std::string_view ketsui[]{
            "0013-0000","0014-0001","0015-0002","0016-0003","0017-0004","0018-0005",
            "0019-0000","0020-0001","0021-0002","0022-0003"};
        static constexpr std::string_view esprade[]{
            "0013-0000","0014-0001","0015-0002","0016-0003","0017-0004",
            "0018-0000","0019-0001","0020-0002","0021-0003"};
        if (game=="ketsui") remaining=ketsui;
        if (game=="esprade") {
            remaining=esprade;
            multiplier=16;
        }
        if (game=="ketsui" || game=="garegga" || game=="esprade" ||
            game=="feveron" || game=="daioujou") phase=Phase::Armed;
    }
    void Stop() noexcept { phase=Phase::Off; }
    void Opened(std::string_view path, std::int64_t now=Now()) noexcept {
        auto state=phase.load();
        if (state==Phase::Off) return;
        if (state==Phase::Armed) {
            if (path!="/app0/ps4data_info.psb.m") return;
            began=now;
            last=now;
            phase.compare_exchange_strong(state,Phase::Loading);
        } else if (path=="/app0/ps4data_body.bin" || path=="/app0/ps4data_patch_body.bin") {
            last=now;
        }
    }
    void Mount(std::string_view name, unsigned mode, std::int64_t now=Now()) noexcept {
        if (phase==Phase::SystemRead && mode==1 && !remaining.empty() && name==remaining.front()) {
            if (!slotDeadline.load()) slotDeadline=now+200;
            remaining=remaining.subspan(1);
            return;
        }
        auto expected=Phase::Loading;
        if (name!="0008-0000" || mode!=1 ||
            !phase.compare_exchange_strong(expected,Phase::SystemRead)) Stop();
    }
    bool Active() noexcept {
        const auto state=phase.load();
        if (state==Phase::Off || state==Phase::Armed) return false;
        return ActiveAt(Now());
    }
    bool ActiveAt(std::int64_t now) noexcept {
        const auto state=phase.load();
        if (state==Phase::Off || state==Phase::Armed) return false;
        const auto deadline=slotDeadline.load();
        if ((deadline && now>=deadline) || now-began>=StartupTimer::limit_ms || now-last>=900) { Stop(); return false; }
        return true;
    }
};
inline StartupLoad startup_load;
} // namespace kt
