#pragma once
#include "sdl_window.h"
#include "host_services.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace Ketsui::GpuCore {
inline bool ValidWindow(void* window) {
#ifdef _WIN32
    return window && IsWindow(static_cast<HWND>(window));
#else
    auto* host = static_cast<const LinuxWindow*>(window);
    return host && host->surface && host->display && host->width && host->height;
#endif
}

inline Frontend::WindowSystemInfo WindowInfo(void* window, const HostSettings* settings = nullptr) {
    using Type = Frontend::WindowSystemType;
    if (!window && (!settings || !settings->presentation_support)) return {};
#ifdef _WIN32
    return {.render_surface = window, .type = Type::Windows};
#else
    if (!window) return {.type = settings->wayland ? Type::Wayland : Type::X11};
    const auto& host = *static_cast<const LinuxWindow*>(window);
    return {.display_connection = host.display, .render_surface = host.surface,
            .type = host.wayland ? Type::Wayland : Type::X11, .host_window = host};
#endif
}

inline bool WindowSize(const Frontend::WindowSystemInfo& info, unsigned& width, unsigned& height) {
#ifdef _WIN32
    auto window = static_cast<HWND>(info.render_surface);
    RECT rect{};
    if (!IsWindow(window) || !GetClientRect(window, &rect)) return false;
    width = IsIconic(window) ? 0 : rect.right;
    height = IsIconic(window) ? 0 : rect.bottom;
#else
    if (!info.host_window.width || !info.host_window.height) return false;
    width = info.host_window.width->load();
    height = info.host_window.height->load();
#endif
    return true;
}

inline unsigned long HostThreadId() {
#ifdef _WIN32
    return GetCurrentThreadId();
#else
    return static_cast<unsigned long>(gettid());
#endif
}
}
