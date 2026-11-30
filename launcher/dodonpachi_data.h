#pragma once
#include "common/launch.h"

namespace cave::launcher {
fs::path FindArcadeZip(std::string_view game,const fs::path& data);
void ConfigureArcadeFiles(LaunchSpec& launch, const fs::path& eeprom);
}
