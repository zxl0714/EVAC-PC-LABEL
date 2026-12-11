#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace cave::ps2 {
// Guest-facing SPU2 registers and sample RAM. Called by the IOP owner thread;
// audio-device queueing belongs to the host and does not access this object.
class SpuDevice {
public:
    static constexpr uint32_t SampleRate=48000;
    static constexpr size_t MaxRenderFrames=256;
    SpuDevice();
    ~SpuDevice();
    SpuDevice(const SpuDevice&)=delete;
    SpuDevice& operator=(const SpuDevice&)=delete;
    void Reset();
    // Host gains as percentages; guest registers retain their original values.
    void SetVolumes(unsigned stream, unsigned voices) noexcept;
    uint16_t Read16(uint32_t address) const;
    void Write16(uint32_t address,uint16_t value);
    // Returns transferred bytes. A block-mode stream can apply backpressure.
    size_t Transfer(unsigned core,std::span<uint8_t> bytes,bool toSpu);
    void Render(std::span<int16_t> stereo);
    struct StreamStats {
        size_t bytes{}, nonSilentBytes{};
        uint32_t blocked{};
        int left{}, right{};
        unsigned mode{};
    };
    StreamStats TakeStreamStats(unsigned core);
    bool IrqPending() const;
    // Call on the IOP owner thread at a quiescent boundary.
    std::vector<uint8_t> SaveState() const;
    void LoadState(std::span<const uint8_t> state);
private:
    class Impl;
    std::unique_ptr<Impl> impl;
};
}
