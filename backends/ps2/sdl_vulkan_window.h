#pragma once

#include "../../common/sdl_virtual_key.h"
#include <functional>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <glib.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cave::ps2 {
class SdlVulkanWindow {
    SDL_Window* handle_{};
    bool owned_{};



public:
    SdlVulkanWindow(unsigned width, unsigned height, const std::wstring& title, SDL_Window* existing)
        : handle_(existing), owned_(!existing) {
        if (!owned_) return;
        // wchar_t stores a full Unicode code point on Linux.
        const std::vector<gunichar> codepoints(title.begin(),title.end());
        std::unique_ptr<gchar, decltype(&g_free)> utf8(
            g_ucs4_to_utf8(codepoints.data(),codepoints.size(),nullptr,nullptr,nullptr),g_free);
        if (!utf8) throw std::runtime_error("Invalid PS2 window title");
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
        handle_ = SDL_CreateWindow(utf8.get(), width, height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
        if (!handle_) {
            const std::string message = SDL_GetError();
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            throw std::runtime_error(message);
        }
    }
    ~SdlVulkanWindow() {
        if (owned_) {
            SDL_DestroyWindow(handle_);
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    }
    SdlVulkanWindow(const SdlVulkanWindow&) = delete;
    SdlVulkanWindow& operator=(const SdlVulkanWindow&) = delete;
    // The callback receives this window's input, then nullptr once the SDL queue is drained.
    std::function<bool(const SDL_Event*,bool)> closeShortcut;
    SDL_Window* Get() const { return handle_; }
    bool Minimized() const { return SDL_GetWindowFlags(handle_) & SDL_WINDOW_MINIMIZED; }
    bool Focused() const { return SDL_GetWindowFlags(handle_) & SDL_WINDOW_INPUT_FOCUS; }
    void ToggleFullscreen() {
        const bool enter = !(SDL_GetWindowFlags(handle_) & SDL_WINDOW_FULLSCREEN);
        if (!SDL_SetWindowFullscreen(handle_, enter)) throw std::runtime_error(SDL_GetError());
        if (enter) SDL_HideCursor(); else SDL_ShowCursor();
    }
    std::pair<unsigned,unsigned> Extent() const {
        int width{}, height{};
        if (!SDL_GetWindowSizeInPixels(handle_, &width, &height)) throw std::runtime_error(SDL_GetError());
        return {width,height};
    }
    VkSurfaceKHR CreateSurface(VkInstance instance) const {
        VkSurfaceKHR surface{};
        if (!SDL_Vulkan_CreateSurface(handle_, instance, nullptr, &surface)) throw std::runtime_error(SDL_GetError());
        return surface;
    }
    std::vector<const char*> Extensions() const {
        Uint32 count{};
        const auto names = SDL_Vulkan_GetInstanceExtensions(&count);
        if (!names) throw std::runtime_error(SDL_GetError());
        return {names, names+count};
    }
    template<class KeyHandler>
    void Poll(bool& closed, bool& resized, KeyHandler key) {
        if (!owned_) return; // The parent dispatches events for its own SDL window.
        const auto id = SDL_GetWindowID(handle_);
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) closed = true;
            if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) && event.key.windowID == id) {
                if (closeShortcut && closeShortcut(&event, Focused())) { closed = true; return; }
                if (auto code = SdlVirtualKey(event.key.key)) key(code, event.key.down, event.key.repeat);
            } else if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST && event.window.windowID == id) {
                if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST && closeShortcut) closeShortcut(&event, false);
                if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) closed = true;
                if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) resized = true;
            }
        }
        if (closeShortcut && closeShortcut(nullptr, Focused())) closed = true;
    }
};
}
