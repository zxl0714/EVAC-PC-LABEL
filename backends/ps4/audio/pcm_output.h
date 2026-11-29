#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kt::audio {
struct Configuration { unsigned frames, channels; bool floating; bool standard8 = false; float master_gain = 1.0f; };
std::vector<float> Convert(Configuration configuration, const void* data);
void ApplyGain(float* destination, const std::vector<float>& packet, std::size_t offset, unsigned frames,
               Configuration configuration, const std::array<int,8>& volume, bool downmix_stereo = false);
bool AudioConversionSelfTest();
}
