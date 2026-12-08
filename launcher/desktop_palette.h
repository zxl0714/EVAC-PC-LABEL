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
    0x191b1c, 0x242728, 0x202223, 0x3b4041, 0x2e3333, 0x697573,
    0xe8ebe9, 0xcbd1ce, 0xa5afaa, 0xa5cfb5, 0x82ae95, 0xdaba89,
    0x202324, 0x8a928e, 0x365f4d, 0x426e59, 0xf3f8f4};

inline bool DarkDesktop(const Ini& ini) {
  const auto theme=ini.Get("collection","theme");
  return theme && theme->text=="dark";
}
}
