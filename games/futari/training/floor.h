#pragma once
#include <cstdint>

namespace futari::training {
constexpr uint32_t levels = 10; // Off, 100K ... 900K
constexpr uint32_t total(uint32_t level, uint32_t playType, uint32_t mode, uint32_t value) {
    if (!level || level >= levels || playType != 2 || mode != 0) return value;
    const auto minimum = level * 100000u;
    return static_cast<int32_t>(value) < static_cast<int32_t>(minimum) ? minimum : value;
}
}
