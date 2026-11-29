#pragma once
#include "launcher/game_exit.h"
#include <QKeyEvent>

namespace cave::launcher {
inline unsigned QtBindingKey(const QKeyEvent& event) {
#ifdef _WIN32
    if(event.nativeVirtualKey())return ExitVirtualKey(std::uint16_t(event.nativeVirtualKey()));
#endif
    const int key=event.key();
    const bool keypad=event.modifiers().testFlag(Qt::KeypadModifier);
    if(key>=Qt::Key_0 && key<=Qt::Key_9)return keypad?key::Numpad0+key-Qt::Key_0:key;
    if(key>=Qt::Key_A && key<=Qt::Key_Z)return key;
    if(key>=Qt::Key_F1 && key<=Qt::Key_F24)return key::F1+key-Qt::Key_F1;
    switch(key) {
    case Qt::Key_Backspace:return key::Backspace;
    case Qt::Key_Tab:case Qt::Key_Backtab:return key::Tab;
    case Qt::Key_Enter:case Qt::Key_Return:return key::Enter;
    case Qt::Key_Shift:return key::Shift;
    case Qt::Key_Control:return key::Control;
    case Qt::Key_Alt:return key::Alt;
    case Qt::Key_Escape:return key::Escape;
    case Qt::Key_Space:return key::Space;
    case Qt::Key_PageUp:return key::PageUp;
    case Qt::Key_PageDown:return key::PageDown;
    case Qt::Key_End:return key::End;
    case Qt::Key_Home:return key::Home;
    case Qt::Key_Left:return key::Left;
    case Qt::Key_Up:return key::Up;
    case Qt::Key_Right:return key::Right;
    case Qt::Key_Down:return key::Down;
    case Qt::Key_Insert:return key::Insert;
    case Qt::Key_Delete:return key::Delete;
    case Qt::Key_Minus:return keypad?key::Subtract:key::Minus;
    case Qt::Key_Equal:case Qt::Key_Plus:return keypad?key::Add:key::Plus;
    case Qt::Key_Asterisk:return keypad?key::Multiply:0;
    case Qt::Key_Slash:return keypad?key::Divide:key::Slash;
    case Qt::Key_Comma:return key::Comma;
    case Qt::Key_Period:return keypad?key::Decimal:key::Period;
    case Qt::Key_Semicolon:return key::Semicolon;
    case Qt::Key_Backslash:return key::Backslash;
    case Qt::Key_BracketLeft:return key::LBracket;
    case Qt::Key_BracketRight:return key::RBracket;
    case Qt::Key_Apostrophe:return key::Quote;
    case Qt::Key_QuoteLeft:return key::Backtick;
    case Qt::Key_Pause:return key::Pause;
    case Qt::Key_CapsLock:return key::CapsLock;
    case Qt::Key_NumLock:return key::NumLock;
    case Qt::Key_ScrollLock:return key::ScrollLock;
    default:return 0;
    }
}
}
