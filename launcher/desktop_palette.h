#pragma once
#include "common/ini.h"
#include <QColor>

namespace cave::launcher {
struct DesktopPalette {
  QRgb background, card, muted_card, border, hover, hover_border;
  QRgb text, secondary, muted_text, accent, selection, warning;
  QRgb disabled, disabled_text, action, action_hover, action_text;
};

inline constexpr DesktopPalette kLightDesktop{
    0xf3f4f0, 0xffffff, 0xf6f7f4, 0xd9dfd6, 0xeaf2eb, 0xa0b1a3,
    0x23312d, 0x495a50, 0x687b6d, 0x2f5b42, 0x37644c, 0x90754f,
    0xe7ebe5, 0x859187, 0x2f5b42, 0x3c7152, 0xffffff};
inline constexpr DesktopPalette kDarkDesktop{
    0x191e1c, 0x252c29, 0x202623, 0x465149, 0x32433a, 0x748d7e,
    0xe5ece7, 0xcbd6ce, 0xa9b9ae, 0x9bdbb0, 0x87cda1, 0xe4bc82,
    0x303833, 0x88988d, 0x35664a, 0x427b59, 0xf5fcf7};

inline bool DarkDesktop(const Ini& ini) {
  const auto theme=ini.Get("collection","theme");
  return theme && theme->text=="dark";
}
}
