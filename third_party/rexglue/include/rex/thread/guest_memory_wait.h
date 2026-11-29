// Copyright 2026 EVAC PC LABEL contributors. BSD-3-Clause.
#pragma once
#include <cstdint>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <ctime>
#include <cerrno>
#include <climits>
#endif

namespace rex::thread {
// Both endpoints must use Memory::TranslatePhysical, not different virtual
// aliases of the same guest page. The producer writes first, then notifies.
// A wake is only a reason to re-run the original guest predicate.
inline bool WaitGuestMemoryWord(void* canonical_word, std::uint32_t stored_value,
                                std::uint32_t timeout_ms = 50) {
#if defined(_WIN32)
  return WaitOnAddress(canonical_word, &stored_value, sizeof(stored_value), timeout_ms) != FALSE;
#elif defined(__linux__)
  const timespec timeout{static_cast<time_t>(timeout_ms / 1000), static_cast<long>(timeout_ms % 1000) * 1000000};
  return syscall(SYS_futex, canonical_word, FUTEX_WAIT_PRIVATE, stored_value, &timeout, nullptr, 0) == 0 ||
         errno == EAGAIN || errno == EINTR;
#else
  return false;
#endif
}
inline void NotifyGuestMemoryWord(void* canonical_word) {
#if defined(_WIN32)
  WakeByAddressAll(canonical_word);
#elif defined(__linux__)
  syscall(SYS_futex, canonical_word, FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
#endif
}
}  // namespace rex::thread
