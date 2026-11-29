#pragma once
#include "third_party/ps4/gpu_core/host/linux_window.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>

#include <string_view>

namespace cave { class Ini; }
struct SDL_Window;
union SDL_Event;
struct NativeDisplaySettings;

namespace kt::video {
class SdlWindow {
public:
    using Key = std::function<void(unsigned, bool, unsigned)>;
    bool OpenSdl(const NativeDisplaySettings& display, bool visible, Key key, void (*marker)());
    bool CloseSdl();
    bool WaitForClose(unsigned milliseconds);
    void RequestClose();
    void Event(const union SDL_Event& event);
    std::atomic<SDL_Window*> window{};
    Ketsui::GpuCore::LinuxWindow surface{};
    std::atomic<unsigned> width{}, height{}, toggles{};
    std::atomic<bool> fullscreen{}, quit_requested{};
private:
    Key key_;
    void (*marker_)(){};
    std::mutex close_mutex_;
    std::condition_variable close_changed_;
};
}
// Called by the process main thread. Guest callbacks run separately so blocking
// video, gamepad or kernel calls do not stop SDL window events.
int RunNativeVideoSession(std::function<int()> guest, const cave::Ini* config=nullptr, std::string_view game={});
