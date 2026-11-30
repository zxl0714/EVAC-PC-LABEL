#pragma once
#include "common/ini.h"
#include <span>

namespace cave {
struct IniEdit { std::string section, key, value; bool erase{}; };
bool IsArcadeRomFile(std::string_view game,const fs::path& file);
#ifdef __linux__
void PublishIniFile(const fs::path& path,std::optional<std::string_view> before,std::string_view text);
#endif
// Preserve all other text, including BOM, comments, case and line endings.
std::string EditIni(std::string_view before, std::span<const IniEdit> changes);
// A missing expected value means the destination must not exist yet.
void UpdateIniFile(const fs::path& path, std::optional<std::string_view> before, std::span<const IniEdit> changes);
// Refuse an editor's intervening changes; replace the complete file atomically.
void UpdateConfig(const fs::path& root, std::string_view before, std::span<const IniEdit> changes);
}  // namespace cave
