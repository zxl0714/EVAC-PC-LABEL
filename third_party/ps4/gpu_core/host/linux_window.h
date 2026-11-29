#pragma once
#include <atomic>

namespace Ketsui::GpuCore {
// The SDL main thread owns the window and publishes its pixel size until detach.
struct LinuxWindow {
    void* display{};
    void* surface{};
    bool wayland{};
    const std::atomic<unsigned>* width{};
    const std::atomic<unsigned>* height{};
};
}
