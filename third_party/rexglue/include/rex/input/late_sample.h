#pragma once
#include <algorithm>
#include <array>
#include <mutex>
#include <cstdint>

namespace rex::input {
// Experimental, single consumer. Budget only from consecutive guest frames
// with one completed Swap between the two polls. Discard stale menu samples.
class LateSampleBudget {
 public:
  uint64_t Begin(uint64_t frame, uint64_t now, uint64_t deadline, uint64_t swap) {
    if (frame == last_frame_) return 0;
    const bool usable = last_poll_ && frame == last_frame_ + 1 && swap > last_poll_ &&
                        deadline > now && deadline - now <= 17000 &&
                        swap <= now && now - last_poll_ >= 12000 && now - last_poll_ < 25000 &&
                        swap - last_poll_ < 16667;
    last_frame_ = frame;
    if (!usable) {
      count_ = 0;
      return 0;
    }
    costs_[count_++ % costs_.size()] = swap - last_poll_;
    if (count_ < costs_.size()) return 0;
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

// Evaluate a hypothetical delay with the following swap. The caller never
// receives a sleep duration, and missing observations do not count as hits.
class LateSampleSimulation {
 public:
  struct Stats { unsigned polls{}, candidates{}, misses{}, unknown{}; };

  bool Observe(uint64_t frame, uint64_t now, uint64_t deadline, uint64_t swap) {
    if (frame == previous_frame_) return false;
    if (delay_) {
      ++stats_.candidates;
      if (frame != previous_frame_ + 1 || swap <= previous_time_ || swap > now) {
        ++stats_.unknown;
      } else if (swap >= previous_deadline_ - delay_) {
        ++stats_.misses;
      }
    }
    previous_frame_ = frame;
    previous_time_ = now;
    previous_deadline_ = deadline;
    delay_ = budget_.Begin(frame, now, deadline, swap);
    budget_.Sampled(now);
    return ++stats_.polls == 300;
  }

  Stats TakeStats() {
    auto result = stats_;
    stats_ = {};
    return result;
  }

 private:
  LateSampleBudget budget_;
  Stats stats_;
  uint64_t previous_frame_ = UINT64_MAX, previous_time_{}, previous_deadline_{}, delay_{};
};
// A guest may poll from different threads on consecutive frames. Share one
// history, but never wait for another poll just to collect diagnostics.
class FirstPollHistory {
 public:
  template <typename ReadPoll>
  bool Record(ReadPoll read, LateSampleSimulation::Stats& result) {
    std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock || !read(simulation_)) return false;
    result = simulation_.TakeStats();
    return true;
  }

 private:
  std::mutex mutex_;
  LateSampleSimulation simulation_;
};
}  // namespace rex::input
