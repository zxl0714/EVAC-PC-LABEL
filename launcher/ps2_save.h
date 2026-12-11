#pragma once
#include "common/launch.h"

namespace cave::launcher {
// Returns the old save's backup directory, or an empty path for a new save.
fs::path ImportPs2Save(const GamePaths& paths, std::string_view game, const fs::path& source);
}
