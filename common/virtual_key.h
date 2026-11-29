#pragma once

// The numeric key codes in saved controller profiles are shared by every platform.
namespace cave::key {
enum : unsigned {
    MouseLeft = 0x01, LeftShift = 0xa0, RightShift = 0xa1,
    Backspace = 0x08, Tab = 0x09, Enter = 0x0d, Shift = 0x10, Control = 0x11,
    Alt = 0x12, Escape = 0x1b, Space = 0x20, PageUp = 0x21, PageDown = 0x22,
    End = 0x23, Home = 0x24, Left = 0x25, Up = 0x26, Right = 0x27, Down = 0x28,
    Insert = 0x2d, Delete = 0x2e, Numpad0 = 0x60, Multiply = 0x6a, Add = 0x6b,
    Subtract = 0x6d, Decimal = 0x6e, Divide = 0x6f, F1 = 0x70
};
}
