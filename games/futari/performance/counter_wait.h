#pragma once
#include <cstdint>
#ifdef _WIN32
#include <windows.h>
#else
#include <atomic>
#include <rex/thread/guest_memory_wait.h>
#endif

namespace futari::performance {
// Wait on the original aligned guest word, in its stored byte order. The
// original guest load/compare/branch still runs after this returns, including
// spurious wakes. No counter, deadline or game state is synthesized here.
#ifndef _WIN32
// The guest counter is 64-bit and a Linux futex compares 32 bits. Snapshot the
// wake generation before checking all eight guest bytes so a concurrent write
// and notification cannot be lost before entering the futex.
inline std::atomic<uint32_t> counter_generation{0};
#endif
inline bool WaitCounter(void* address, std::uint64_t stored_expected,
                        uint32_t timeout_ms = 50) {
#ifdef _WIN32
    return WaitOnAddress(address, &stored_expected, sizeof(stored_expected), timeout_ms) != FALSE;
#else
    const auto generation=counter_generation.load(std::memory_order_acquire);
    std::atomic_ref<uint64_t> counter(*static_cast<uint64_t*>(address));
    return counter.load(std::memory_order_acquire)!=stored_expected ||
        rex::thread::WaitGuestMemoryWord(&counter_generation,generation,timeout_ms);
#endif
}
inline void NotifyCounter(void* address) {
#ifdef _WIN32
    WakeByAddressAll(address);
#else
    counter_generation.fetch_add(1,std::memory_order_release);
    rex::thread::NotifyGuestMemoryWord(&counter_generation);
#endif
}
void StartCounterWait();
void StopCounterWait();
}
