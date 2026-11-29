#pragma once
#include <climits>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <glib.h>
#endif

namespace kt::content {
inline bool ValidUtf8(std::string_view text) {
    if (text.empty()) return true;
    if (text.size() > INT_MAX) return false;
#ifdef _WIN32
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0) > 0;
#else
    return g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr);
#endif
}
}
