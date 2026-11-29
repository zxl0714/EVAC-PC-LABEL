#pragma once
#include "common/data_import.h"
#include <atomic>

namespace cave::launcher {
struct Ps4PkgInput {
    fs::path file;
    std::string passcode;
};
CopyResult ImportPs4Game(const fs::path& root, const Game& game,
                         const std::vector<Ps4PkgInput>& inputs, const CopyProgress& progress,
                         const std::atomic_bool& cancelled);
}
