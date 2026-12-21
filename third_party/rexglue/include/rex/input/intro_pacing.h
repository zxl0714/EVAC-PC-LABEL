#pragma once
#include <cstdint>

namespace rex::input {
// One title per process. Only the VBlank worker advances this state. Budget
// counts guest display intervals, never host presentation or polling calls.
class IntroPacing {
 public:
  enum class Change { None, Start, Restore };

  Change Advance(uint64_t frame, uint64_t now_ms, int budget, bool polled,
                 bool input, double rate) {
    if (done_) return Change::None;
    if (input || budget <= 0 || budget > 600 || (!first_ && frame > 120))
      return Finish();
    if (!polled) return Change::None;
    if (!first_) first_ = frame;
    const auto elapsed = frame - first_;
    if (elapsed >= static_cast<uint64_t>(budget)) return Finish();
    if (active_) {
      if (now_ms - started_ms_ >= 2000 || rate != speed) return Finish();
    } else if (elapsed >= 24) {
      // Leave initialization at normal speed and respect custom clock rates.
      if (rate != 1.0) return Finish();
      active_ = true;
      started_ms_ = now_ms;
      return Change::Start;
    }
    return Change::None;
  }
  bool done() const { return done_; }
  static constexpr double speed = 8.0;

 private:
  Change Finish() {
    done_ = true;
    return active_ ? Change::Restore : Change::None;
  }
  bool active_{}, done_{};
  uint64_t first_{}, started_ms_{};
};
}  // namespace rex::input
