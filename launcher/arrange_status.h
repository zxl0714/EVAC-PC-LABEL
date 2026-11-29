#pragma once
#include "common/daioujou_music.h"
#include "launcher/strings.h"

namespace cave::launcher {
inline std::wstring ArrangeWarning(const daioujou::ArrangeStatus& status,Language language) {
  if(!status.Problem())return {};
  const auto key=status.state==daioujou::ArrangeState::Missing?L"X Arrange 未启用：缺少 ":
      L"X Arrange 未启用：文件不匹配或无法读取 ";
  // The inspected cue names come from the ASCII X Arrange manifest.
  const std::string_view file=status.file.empty()?std::string_view("x-arrange/"):status.file;
  return std::wstring(Translate(language,key))+std::wstring(file.begin(),file.end());
}
}
