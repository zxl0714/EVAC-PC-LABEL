#pragma once
#include "pcm_output.h"
#include <cstdint>
#include <memory>

namespace kt::audio {
struct Snapshot {
    std::uint64_t stream_id{};
    std::uint64_t submitted_frames{}, written_frames{}, consumed_frames{}, underruns{};
    std::uint64_t submissions{}, last_submit_clock_us{}, last_underrun_clock_us{};
    std::uint64_t submit_gap_us{}, submit_wait_us{}, max_submit_gap_us{}, max_submit_wait_us{}, max_pump_gap_us{};
    unsigned padding{}, device_capacity{}, waiting{};
    bool pending{}, closed{}, retired{};
    long failure{};
};
struct Port;
inline constexpr long kOutputAborted = static_cast<std::int32_t>(0x80004004u);
inline constexpr long kOutputNoMemory = static_cast<std::int32_t>(0x8007000eu);
class OutputEngine {
public:
    OutputEngine();
    ~OutputEngine();
    OutputEngine(const OutputEngine&) = delete;
    OutputEngine& operator=(const OutputEngine&) = delete;
    long ReadyResult() const;
    std::shared_ptr<Port> Open(Configuration configuration, long& result);
    static long Submit(const std::shared_ptr<Port>& port, const void* data);
    static long Volume(const std::shared_ptr<Port>& port, unsigned flags, int value);
    static long Close(const std::shared_ptr<Port>& port);
    static Snapshot Inspect(const std::shared_ptr<Port>& port);
    void Stop();
private:
    struct Implementation;
    std::unique_ptr<Implementation> impl_;
};
}
