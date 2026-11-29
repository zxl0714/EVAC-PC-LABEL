#pragma once
#include "common/ini.h"

namespace cave::launcher {
inline constexpr auto kSdojRecompDirectory="external/SDOJ-Recomp";
inline constexpr auto kSdojRecompProject=L"https://github.com/eandis/SDOJ-Recomp";
inline constexpr auto kSdojRecompRelease=L"https://github.com/eandis/SDOJ-Recomp/releases/latest";

inline bool ReadSdojRecomp(const Ini& ini) {
  const auto choice=ini.Get("game.sdoj","eandis");
  return choice && choice->text=="true";
}

}
