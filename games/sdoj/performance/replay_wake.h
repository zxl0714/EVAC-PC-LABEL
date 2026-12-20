#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace sdoj::performance {
// Only the storage thread may execute the guest's storage service. A wake
// acknowledges a service pass, never a successful read. The title still
// checks its own pending flag, status and free space on the next poll.
class ReplayWake {
public:
    using Clock = std::chrono::steady_clock;
    void Start(std::uint32_t object) { active_.store(object); }

    void Stop() {
        std::lock_guard lock(mutex_);
        active_.store(0);
        event_.notify_all();
    }

    bool ServiceUntil(Clock::time_point deadline) {
        std::unique_lock lock(mutex_);
        if (!active_.load() || Clock::now() >= deadline) return false;
        requested_ = true;
        event_.notify_one();
        return event_.wait_until(lock, deadline, [&] { return !requested_; });
    }

    // Worker-local state covers a single original 10 ms wait, even if
    // several requests arrive. Never delay the normal stop check indefinitely.
    struct Window {
        Clock::time_point deadline{};
        std::uint32_t object{};
    };

    bool Wake(Window& window, std::uint32_t object, std::uint32_t& delay) {
        if (!window.object) {
            if (!object || active_.load() != object || delay != 10) return false;
            window = {Clock::now() + std::chrono::milliseconds(delay), object};
        }
        std::unique_lock lock(mutex_);
        while (!requested_ && active_.load() == object && Clock::now() < window.deadline)
            event_.wait_until(lock, window.deadline);
        if (requested_ && active_.load() == object && Clock::now() < window.deadline)
            return true;
        window = {};
        delay = 0; // This iteration already waited here.
        return false;
    }

    bool Done(const Window& window, std::uint32_t object) {
        if (!window.object || window.object != object) return false;
        std::lock_guard lock(mutex_);
        requested_ = false;
        event_.notify_one();
        return true;
    }

private:
    std::atomic<std::uint32_t> active_{};
    std::mutex mutex_;
    std::condition_variable event_;
    bool requested_{};
};
} // namespace sdoj::performance
