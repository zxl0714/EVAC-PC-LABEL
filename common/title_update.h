#pragma once
#include "common/catalogue.h"
namespace cave {
void InstallTitleUpdate(const Game& game,const fs::path& data,VerificationCache* cache=nullptr);
}
