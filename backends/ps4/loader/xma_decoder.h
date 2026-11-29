#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace cave::ps4 {
inline constexpr unsigned kXmaPacketBytes=2048;
struct Xma {
    std::span<const std::uint8_t> format, packets;
    unsigned rate{}, samples{}, loop_start{}, loop_length{};
};

std::vector<std::uint8_t> DecodeXma2(const Xma& stream);
}
