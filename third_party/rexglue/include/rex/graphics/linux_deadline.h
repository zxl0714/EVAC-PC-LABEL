#pragma once

#include <cerrno>
#include <cstdint>
#include <ctime>

namespace rex::graphics {
inline uint64_t LinuxMonotonicNs() {
  timespec now{};
  if (clock_gettime(CLOCK_MONOTONIC, &now)) return 0;
  return uint64_t(now.tv_sec) * 1000000000 + now.tv_nsec;
}

// Retry the same deadline after signals, without spinning or extending a frame.
inline bool LinuxSleepUntil(uint64_t ns) {
  const timespec deadline{static_cast<time_t>(ns / 1000000000),
                          static_cast<long>(ns % 1000000000)};
  int result;
  do {
    result = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, nullptr);
  } while (result == EINTR);
  return result == 0;
}
}  // namespace rex::graphics
