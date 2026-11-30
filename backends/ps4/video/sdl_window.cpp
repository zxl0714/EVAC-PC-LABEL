#include "sdl_window.h"
#include "../native_pad.h"
#include "../native_video.h"
#include "common/sdl_game_exit.h"
#include <SDL3/SDL.h>
#include <chrono>
#include <cstdio>
#include <future>
#include <memory>
#include <stdexcept>

namespace {
// Only the SDL main thread publishes or uses the active event target.
kt::video::SdlWindow* active{};
bool OnMain(std::function<void()> operation) {
    if (SDL_IsMainThread()) { operation(); return true; }
    std::exception_ptr error;
    auto run = [&] {
        try { operation(); } catch (...) { error = std::current_exception(); }
    };
    if (!SDL_RunOnMainThread([](void* context) { (*static_cast<decltype(run)*>(context))(); }, &run, true)) return false;
    if (error) std::rethrow_exception(error);
    return true;
}
}
namespace kt::video {
bool SdlWindow::OpenSdl(const NativeDisplaySettings& display, bool visible, Key key, void (*marker)()) {
    key_ = std::move(key);
    marker_ = marker;
    return OnMain([&] {
        if (active) throw std::runtime_error("SDL video port already open");
        std::unique_ptr<char, decltype(&SDL_free)> title(SDL_iconv_wchar_utf8(display.title.c_str()), SDL_free);
        if (!title) throw std::runtime_error("Invalid game window title");
        auto flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
        if (display.fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> created(
            SDL_CreateWindow(title.get(), display.window_width, display.window_height, flags), SDL_DestroyWindow);
        if (!created) throw std::runtime_error(SDL_GetError());
        if (visible && !SDL_ShowWindow(created.get())) throw std::runtime_error(SDL_GetError());
        int w{}, h{};
        if (!SDL_GetWindowSizeInPixels(created.get(), &w, &h)) throw std::runtime_error(SDL_GetError());
        width = w; height = h; fullscreen = display.fullscreen;
        const auto properties = SDL_GetWindowProperties(created.get());
        const bool wayland = std::string_view(SDL_GetCurrentVideoDriver()) == "wayland";
        const auto native = wayland ? SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr)
            : reinterpret_cast<void*>(SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
        const auto connection = SDL_GetPointerProperty(properties, wayland ? SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER :
            SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
        surface = {connection, native, wayland, &width, &height};
        if (fullscreen) SDL_HideCursor();
        NativePadAttachWindow(created.get());
        NativePadWindowFocus(created.get(), SDL_GetWindowFlags(created.get()) & SDL_WINDOW_INPUT_FOCUS);
        window = created.release();
        active = this;
    });
}
bool SdlWindow::CloseSdl() {
    return OnMain([&] {
        if (active != this) throw std::runtime_error("Unexpected SDL video port");
        auto* host = window.exchange(nullptr);
        active = nullptr;
        NativePadDetachWindow(host);
        if (fullscreen) SDL_ShowCursor();
        SDL_DestroyWindow(host);
    });
}
bool SdlWindow::WaitForClose(unsigned milliseconds) {
    std::unique_lock lock(close_mutex_);
    return close_changed_.wait_for(lock, std::chrono::milliseconds(milliseconds), [this] { return quit_requested.load(); });
}
void SdlWindow::RequestClose() {
    auto* host = window.load();
    NativePadWindowFocus(host, false);
    {
        std::lock_guard lock(close_mutex_);
        quit_requested = true;
    }
    close_changed_.notify_all();
    SDL_HideWindow(host);
}
void SdlWindow::Event(const SDL_Event& event) {
    auto* host = window.load();
    if (event.type != SDL_EVENT_QUIT && SDL_GetWindowFromEvent(&event) != host) return;
    switch (event.type) {
    case SDL_EVENT_QUIT: case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
        RequestClose();
        break;
    }
    case SDL_EVENT_WINDOW_MINIMIZED: width = 0; height = 0; break;
    case SDL_EVENT_WINDOW_RESTORED: case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
        int w{}, h{};
        if (SDL_GetWindowSizeInPixels(host, &w, &h)) { width = w; height = h; }
        break;
    }
    case SDL_EVENT_WINDOW_FOCUS_GAINED: case SDL_EVENT_WINDOW_FOCUS_LOST:
        NativePadWindowFocus(host, event.type == SDL_EVENT_WINDOW_FOCUS_GAINED);
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) key_(0, false, 0);
        break;
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: {
        const auto& k = event.key;
        if (k.key == SDLK_F11 || (k.key == SDLK_RETURN && (k.mod & SDL_KMOD_ALT))) {
            if (k.down && !k.repeat && SDL_SetWindowFullscreen(host, !fullscreen)) {
                fullscreen = !fullscreen;
                if (fullscreen) SDL_HideCursor(); else SDL_ShowCursor();
                ++toggles;
            }
            break;
        }
        const auto code = cave::SdlVirtualKey(k.key);
        if (code) {
            const auto buttons = NativePadWindowKey(host, code, k.down);
            if (!k.repeat) key_(code, k.down, buttons);
        }
        if (k.down && !k.repeat && k.key == SDLK_F8) marker_();
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_LEFT && NativePadMouseLeftMapped()) {
            const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            const auto buttons = NativePadWindowKey(host, cave::key::MouseLeft, down);
            key_(cave::key::MouseLeft, down, buttons);
        }
        break;
    }
}
}
NativeVideoSession::NativeVideoSession() {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
}

NativeVideoSession::~NativeVideoSession() {
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

int NativeVideoSession::Run(std::function<int()> guest, const cave::Ini* config, std::string_view game) {
    PrepareNativePadHost();
    cave::SdlGameExit exit;
    if (config) exit.Configure(*config, game);
    SDL_WindowID previousWindow{};
    auto result = std::async(std::launch::async, std::move(guest));
    while (result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        SDL_Event event;
        const bool received = SDL_WaitEventTimeout(&event, 10);
        if (!active) continue;
        if (!exit.Enabled()) {
            if (received) active->Event(event);
            continue;
        }
        auto* window = active->window.load();
        const auto id = SDL_GetWindowID(window);
        if (id != previousWindow) { exit.Reset(); previousWindow = id; }
        const bool focused = SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS;
        if (received) {
            if (SDL_GetWindowFromEvent(&event) == window && exit.Event(event, focused)) active->RequestClose();
            else active->Event(event);
        }
        if (!active->quit_requested && exit.PollController(focused)) active->RequestClose();
    }
    CloseNativeVideoSessionWindow();
    return result.get();
}
