#pragma once
#include "virtual_key.h"
#include <SDL3/SDL_keycode.h>

namespace cave {
inline unsigned SdlVirtualKey(SDL_Keycode code) {
    using namespace cave::key;
    if (code >= SDLK_A && code <= SDLK_Z) return 'A' + code - SDLK_A;
    if (code >= SDLK_0 && code <= SDLK_9) return '0' + code - SDLK_0;
    if (code >= SDLK_F1 && code <= SDLK_F12) return F1 + code - SDLK_F1;
    if (code >= SDLK_F13 && code <= SDLK_F24) return F1 + 12 + code - SDLK_F13;
    if (code >= SDLK_KP_1 && code <= SDLK_KP_9) return Numpad0 + 1 + code - SDLK_KP_1;
    switch (code) {
    case SDLK_BACKSPACE: return Backspace;
    case SDLK_TAB: return Tab;
    case SDLK_KP_ENTER: case SDLK_RETURN: return Enter;
    case SDLK_LSHIFT: case SDLK_RSHIFT: return Shift;
    case SDLK_LCTRL: case SDLK_RCTRL: return Control;
    case SDLK_LALT: case SDLK_RALT: return Alt;
    case SDLK_ESCAPE: return Escape;
    case SDLK_SPACE: return Space;
    case SDLK_PAGEUP: return PageUp;
    case SDLK_PAGEDOWN: return PageDown;
    case SDLK_END: return End;
    case SDLK_HOME: return Home;
    case SDLK_LEFT: return Left;
    case SDLK_UP: return Up;
    case SDLK_RIGHT: return Right;
    case SDLK_DOWN: return Down;
    case SDLK_INSERT: return Insert;
    case SDLK_DELETE: return Delete;
    case SDLK_KP_0: return Numpad0;
    case SDLK_KP_MULTIPLY: return Multiply;
    case SDLK_KP_PLUS: return Add;
    case SDLK_KP_MINUS: return Subtract;
    case SDLK_KP_PERIOD: return Decimal;
    case SDLK_KP_DIVIDE: return Divide;
    case SDLK_MINUS: return Minus;
    case SDLK_EQUALS: return Plus;
    case SDLK_COMMA: return Comma;
    case SDLK_PERIOD: return Period;
    case SDLK_SEMICOLON: return Semicolon;
    case SDLK_SLASH: return Slash;
    case SDLK_BACKSLASH: return Backslash;
    case SDLK_LEFTBRACKET: return LBracket;
    case SDLK_RIGHTBRACKET: return RBracket;
    case SDLK_APOSTROPHE: return Quote;
    case SDLK_GRAVE: return Backtick;
    case SDLK_PAUSE: return Pause;
    case SDLK_CAPSLOCK: return CapsLock;
    case SDLK_NUMLOCKCLEAR: return NumLock;
    case SDLK_SCROLLLOCK: return ScrollLock;
    default: return 0;
    }
}
}
