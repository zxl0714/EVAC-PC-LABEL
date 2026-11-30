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
// The main thread selects the SDL display before Vulkan creates its instance.
// The session outlives the GPU and its presentation surfaces.
class NativeVideoSession {
public:
    NativeVideoSession();
    ~NativeVideoSession();
    NativeVideoSession(const NativeVideoSession&) = delete;
    NativeVideoSession& operator=(const NativeVideoSession&) = delete;
    int Run(std::function<int()> guest, const cave::Ini* config=nullptr, std::string_view game={});
};
