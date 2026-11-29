#pragma once
#include "common/data_import.h"
#include <atomic>

namespace cave::launcher {
CopyResult ImportXboxGame(const fs::path& root,const Game& game,const fs::path& file,
                          const CopyProgress& progress,const std::atomic_bool& cancelled);
}
