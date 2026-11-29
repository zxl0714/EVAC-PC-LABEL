#pragma once
#include <filesystem>
namespace cave {
// The owning caller releases the directory lock by closing the descriptor.
int LockLinuxDirectory(const std::filesystem::path& directory);
}
