#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace kt::content { class ReadOnlyFile; }

namespace cave::ps4 {
bool ModulePath(const char* path, std::string& filename);
std::string SymbolNid(std::string_view name);
void VerifyModuleDigest(kt::content::ReadOnlyFile& source, const std::array<std::uint8_t, 32>& expected);
std::span<const char* const> LinkedOriginalModules(const std::array<std::uint8_t,32>& contract);
}
