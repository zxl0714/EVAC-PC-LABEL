#pragma once
#include "provider_registry.h"

namespace cave::launcher {
inline const Provider& SdojProvider() { return BundledProvider("sdoj",Adapter::Sdoj); }
inline const auto& kSdojRecompDirectory=SdojProvider().directory;
inline const auto& kSdojRecompProject=SdojProvider().project;
inline const auto kSdojRecompRelease=kSdojRecompProject+L"/releases/latest";

inline bool ReadSdojRecomp(const Ini& ini) {
  const auto choice=ini.Get("game.sdoj","eandis");
  return choice && choice->text=="true";
}

}
