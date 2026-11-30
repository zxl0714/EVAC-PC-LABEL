#pragma once
#include "launcher/game_exit.h"
#include <xcb/xcb.h>
#include <bitset>
#include <chrono>
#include <memory>

namespace cave::launcher {
class MenuController;

// External games draw their own X11/XWayland windows and handle normal window-close requests.
class ExternalGameExit {
public:
    static std::unique_ptr<ExternalGameExit> Create(const Ini& ini, std::string_view game);
    bool UsesController() const { return usesController_; }
    void Poll(uint32_t pid, MenuController* controller);
private:
    explicit ExternalGameExit(GameExitShortcuts bindings);
    void MapKeys();
    void WatchKeys(xcb_window_t window, bool enabled);
    bool ReadPressedKeys();
    bool ChordDown() const;
    xcb_window_t GameWindow(uint32_t pid, xcb_window_t focus);
    void RequestClose(xcb_window_t window);
    GameExitShortcuts bindings_;
    std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)> connection_;
    xcb_atom_t pidAtom_{}, protocols_{}, deleteWindow_{};
    xcb_window_t focus_{}, window_{};
    std::chrono::steady_clock::time_point nextOwnerCheck_{};
    std::array<std::vector<xcb_keycode_t>, 2> codes_;
    std::bitset<256> pressed_;
    bool usesController_{};
    bool keyboardArmed_{};
};
}
