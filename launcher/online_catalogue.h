#pragma once
#include "provider_registry.h"
#include <future>

namespace cave::launcher {
enum class CatalogueStatus { Updated,Current,Failed,Disabled };
std::shared_future<CatalogueStatus> RefreshCatalogue(const fs::path& root,bool manual=false);
}
