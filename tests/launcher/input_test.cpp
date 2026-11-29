#include "common/sdl_game_exit.h"

#include <iostream>
#include <thread>

using namespace cave::launcher;

namespace {
void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckExitKeyboard() {
    cave::SdlGameExit shortcut;
    const auto key = [&](SDL_Keycode code, SDL_Scancode scan, bool down, bool focused=true, bool repeat=false) {
        SDL_Event event{};
        event.key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.key = code; event.key.scancode = scan; event.key.down = down; event.key.repeat = repeat;
        return shortcut.Event(event, focused);
    };
    shortcut.Configure(cave::Ini::Parse("[collection]\n"), "ibara");
    Check(!shortcut.Enabled() && !key(SDLK_ESCAPE,SDL_SCANCODE_ESCAPE,true), "Empty shortcut closed the game");
    shortcut.Configure(cave::Ini::Parse("[collection]\ngame_exit_key = Control + P\n"), "ibara");
    Check(!key(SDLK_P,SDL_SCANCODE_P,true), "First key closed the game");
    Check(key(SDLK_RCTRL,SDL_SCANCODE_RCTRL,true), "Reverse order chord did not close the game");
    Check(!key(SDLK_LCTRL,SDL_SCANCODE_LCTRL,true), "Second modifier generated a duplicate close");
    Check(!key(SDLK_RCTRL,SDL_SCANCODE_RCTRL,false) && !key(SDLK_P,SDL_SCANCODE_P,false),
          "Key release generated a close");
    Check(key(SDLK_P,SDL_SCANCODE_P,true), "Releasing one Ctrl also released the other");
    SDL_Event loss{}; loss.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    shortcut.Event(loss,false);
    Check(!key(SDLK_P,SDL_SCANCODE_P,true,false) && !key(SDLK_LCTRL,SDL_SCANCODE_LCTRL,true),
          "Shortcut carried pressed keys between windows");
    Check(!key(SDLK_P,SDL_SCANCODE_P,true,true,true), "Key repeat completed a chord");
    shortcut.Configure(cave::Ini::Parse("[collection]\nbig_picture_exit_key = F6\n"), "ibara");
    Check(key(SDLK_F6,SDL_SCANCODE_F6,true), "Legacy single-key setting was ignored");
}

void CheckStick(MenuController& menu) {
    SDL_VirtualJoystickDesc descriptor{};
    SDL_INIT_INTERFACE(&descriptor);
    descriptor.type = SDL_JOYSTICK_TYPE_ARCADE_STICK;
    descriptor.name = "EVAC menu input test";
    descriptor.nbuttons = 2;
    descriptor.nhats = 1;

    const auto id = SDL_AttachVirtualJoystick(&descriptor);
    Check(id != 0, "Could not attach virtual stick");
    controls::InputDevices::Joystick stick(SDL_OpenJoystick(id), SDL_CloseJoystick);
    Check(bool(stick), "Could not open virtual stick");
    // Hotplug is polled periodically, and a newly opened device must be neutral.
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    Check(menu.Poll() == MenuKey::None, "Connecting a neutral stick produced input");
    Check(SDL_SetJoystickVirtualHat(stick.get(), 0, SDL_HAT_RIGHT), "Could not set hat");
    Check(menu.Poll() == MenuKey::Right, "The menu missed Right");
    Check(SDL_SetJoystickVirtualHat(stick.get(), 0, SDL_HAT_CENTERED), "Could not release hat");
    Check(menu.Poll() == MenuKey::None, "Right remained held");
    Check(SDL_SetJoystickVirtualButton(stick.get(), 0, true), "Could not set button");
    Check(menu.Poll() == MenuKey::Confirm, "The menu missed Confirm");
    Check(menu.Poll() == MenuKey::None, "A held Confirm generated a second press");
    SDL_SetJoystickVirtualButton(stick.get(), 0, false);
    char guid[33]{};
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, sizeof(guid));
    cave::SdlGameExit shortcut;
    shortcut.Configure(cave::Ini::Parse(std::string("[game_exit_controller]\n")+guid+" = b0,h0.2\n"), "ibara");
    const auto poll = [&] {
        SDL_UpdateJoysticks();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return shortcut.PollController(true);
    };
    Check(!poll(), "New device triggered exit");
    SDL_Event marker{};
    marker.type=SDL_RegisterEvents(1);
    Check(SDL_PushEvent(&marker), "Could not queue test event");
    SDL_SetJoystickVirtualButton(stick.get(), 0, true);
    Check(!poll(), "One button of the stick chord triggered exit");
    SDL_SetJoystickVirtualHat(stick.get(), 0, SDL_HAT_RIGHT);
    Check(poll() && !poll(), "Stick chord did not generate one close");
    Check(SDL_HasEvent(marker.type), "Shortcut polling consumed a game event");
    shortcut.Reset();
    Check(!poll(), "Regaining focus triggered a held stick chord");
    stick.reset();
    Check(SDL_DetachVirtualJoystick(id), "Could not detach virtual stick");
    Check(menu.Poll() == MenuKey::None, "Unplugging generated input");
}
}  // namespace

int main() {
    try {
        MenuController menu;
        CheckExitKeyboard();
        CheckStick(menu);
        CheckStick(menu);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
