#pragma once

#include "common/death_label_host.h"
#include "common/launch.h"
#include <span>

#ifdef _WIN32
struct _CONTEXT;
#endif

namespace cave::ps4 {
class DaioujouDeathLabel final {
public:
    DaioujouDeathLabel() = default;
    ~DaioujouDeathLabel();
    DaioujouDeathLabel(const DaioujouDeathLabel&) = delete;
    DaioujouDeathLabel& operator=(const DaioujouDeathLabel&) = delete;

    bool Prepare(const fs::path& root, const Ini& ini, std::string_view profile);
    void SetGadgetSprites(fs::path path) { gadget_sprites_ = std::move(path); }
    DeathLabelResult Run(const DeathLabelActions& actions, const DeathLabelScreen& screen,
                         const DeathLabelAudio& audio);
#ifdef _WIN32
    static void WriteGraphicsCrashTrace(void* file, const _CONTEXT& fault) noexcept;
#endif
    static void InstallBinding(std::span<std::uint8_t> image, std::span<const std::uint8_t,32> identity);

private:
    fs::path prepared_, disc_, profile_, gadget_sprites_, controls_config_;
    void* library_{};
    void* thunk_{};
    void* session_{};
    RunDeathLabel entry_{};
    ReleaseDeathLabel release_{};
#ifdef _WIN32
    WriteDeathLabelGraphicsTrace graphics_trace_{};
#endif
    float volume_{};
};
}
