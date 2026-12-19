#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace rex::input {
// Experimental, single consumer. Budget only from consecutive guest frames
// with one completed Swap between the two polls. Discard stale menu samples.
class LateSampleBudget {
 public:
  uint64_t Begin(uint64_t frame, uint64_t now, uint64_t deadline, uint64_t swap) {
    if (frame == last_frame_) return 0;
    const bool usable = last_poll_ && frame == last_frame_ + 1 && swap > last_poll_ &&
                        swap <= now && now - last_poll_ < 25000 && swap - last_poll_ < 16667;
    last_frame_ = frame;
    if (!usable) {
      count_ = 0;
      return 0;
    }
    costs_[count_++ % costs_.size()] = swap - last_poll_;
    if (count_ < costs_.size() || deadline <= now || deadline - now > 17000) return 0;
    // Keep three milliseconds beyond the slowest of the last 16 frames;
    // cap this experiment at 2ms, even when a larger budget appears available.
    const auto reserve = *std::max_element(costs_.begin(), costs_.end()) + 3000;
    return deadline - now > reserve ? std::min<uint64_t>(2000, deadline - now - reserve) : 0;
  }
  void Sampled(uint64_t now) { last_poll_ = now; }

 private:
  std::array<uint64_t,16> costs_{};
  uint64_t last_frame_ = UINT64_MAX, last_poll_ = 0, count_ = 0;
};
}
