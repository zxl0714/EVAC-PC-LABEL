#pragma once

#include "common/sdl_virtual_key.h"
#include "launcher/big_picture.h"
#include <bitset>
#include <cstdio>

namespace cave {
// The game owns SDL's event queue. Use its focused window and leave all other
// events to the runtime, including when PS4 hands its window to Death Label.
class SdlGameExit {
public:
    void Configure(const Ini& ini, std::string_view game) {
        bindings_ = launcher::ReadGameExitShortcuts(ini, game, [](std::string_view message) {
            std::fprintf(stderr, "[game exit] %.*s\n", int(message.size()), message.data());
        });
        if (!bindings_.buttons.empty() || std::ranges::any_of(bindings_.controller_bindings,
                [](const auto& entry){return !entry.second[0].empty();})) {
            try { controller_.emplace(); }
            catch (const std::exception& error) { std::fprintf(stderr, "[game exit] %s\n", error.what()); }
        } else controller_.reset();
        Reset();
    }

    bool HasController() const { return controller_.has_value(); }
    bool Enabled() const { return bindings_.keyboard[0] || HasController(); }

    bool Event(const SDL_Event& event, bool focused) {
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) Reset();
        return focused && (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) && Key(event.key);
    }

    void Reset() {
        for (auto& keys : held_) keys.reset();
        if (controller_) controller_->ResetGameExit();
    }

    bool Key(const SDL_KeyboardEvent& event) {
        if (!bindings_.keyboard[0] || event.repeat || event.scancode <= SDL_SCANCODE_UNKNOWN ||
            event.scancode >= SDL_SCANCODE_COUNT) return false;
        return Key(SdlVirtualKey(event.key), event.scancode, event.down);
    }

    bool Key(unsigned code, unsigned physical, bool down) {
        if (!bindings_.keyboard[0] || physical >= SDL_SCANCODE_COUNT) return false;
        const auto pressed = [&] { return held_[0].any() && (!bindings_.keyboard[1] || held_[1].any()); };
        const bool wasPressed = pressed();
        for (size_t i = 0; i < held_.size(); ++i) {
            if (!down) held_[i].reset(physical);
            else if (code && code == bindings_.keyboard[i]) held_[i].set(physical);
        }
        return !wasPressed && pressed();
    }

    bool PollController(bool focused) {
        if (!controller_ || !focused) return false;
        const auto now = std::chrono::steady_clock::now();
        if (now < next_poll_) return false;
        next_poll_ = now + std::chrono::milliseconds(8);
        return controller_->GameExitAfterEventPump(bindings_);
    }

private:
    launcher::GameExitShortcuts bindings_;
    std::optional<launcher::MenuController> controller_;
    std::array<std::bitset<SDL_SCANCODE_COUNT>, 2> held_{};
    std::chrono::steady_clock::time_point next_poll_{};
};
}
