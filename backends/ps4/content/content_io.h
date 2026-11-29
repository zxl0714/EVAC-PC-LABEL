#pragma once
#include "content_view.h"

namespace kt::content::host {
bool CheckPath(const std::filesystem::path& path);
std::unique_ptr<ReadOnlyFile> Open(const std::filesystem::path& root,
    const std::filesystem::path& relative,bool allow_directory=false);
}
