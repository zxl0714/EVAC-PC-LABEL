#pragma once
#include <cstdint>

namespace sdoj::performance {
// One startup sequence per title process. The game's load and capacity
// check still run to completion, including their normal error handling.
class BootRead {
public:
    static constexpr std::uint32_t original = 180;
    static constexpr std::uint32_t shortened = 12;

    void Configure(bool enabled) {
        phase_ = enabled ? Phase::System : Phase::Off;
    }

    template<class Read>
    bool System(std::uint32_t object, std::uint32_t timer, Read read) {
        if (phase_ != Phase::System || timer != original) return false;
        phase_ = Phase::Off;
        if (read(7088) != 17 || read(7112) != 6 || read(7120) != 0) return false;
        object_ = object;
        phase_ = Phase::Replay;
        return true;
    }

    template<class Read>
    bool Replay(std::uint32_t object, std::uint32_t timer, Read read) {
        if (phase_ != Phase::Replay || timer != original) return false;
        phase_ = Phase::Off;
        // First slot of the four 20-slot lists. Subsequent scans and writes
        // must not inherit the startup timing.
        if (object != object_ || read(7088) != 101 || read(7144) != 2 ||
            read(7152) != 10 || read(7156) != 0 || read(7160) != 0 ||
            read(7164) != 20 || read(7168) != 4) return false;
        phase_ = Phase::Scan;
        return true;
    }

    bool Scanning() const { return phase_ == Phase::Scan; }
    enum class Step { Stop, NextFrame, Dispatch, Poll };

    template<class Read>
    Step AfterCheck(std::uint32_t object, Read read) {
        if (!Scanning()) return Step::Stop;
        if (object != object_ || read(7088) != 101 || read(7144) != 2 ||
            read(7164) != 20 || read(7168) != 4) {
            phase_ = Phase::Off;
            return Step::Stop;
        }
        if (read(7148) || read(8232) || read(7156) >= 4 || read(7160) >= 20)
            return Step::NextFrame;
        switch (read(7152)) {
        case 0: return Step::Dispatch;
        case 10: return Step::Poll;
        default: return Step::NextFrame;
        }
    }

private:
    enum class Phase { Off, System, Replay, Scan };
    Phase phase_{Phase::Off};
    std::uint32_t object_{};
};
} // namespace sdoj::performance
