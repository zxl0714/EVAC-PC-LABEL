#pragma once
#include "common/ini.h"
#include <map>

namespace cave::launcher {
enum class Adapter { Arcade, Sdoj, Native };
struct Provider {
    std::string id, title, edition, directory, repository;
    Adapter adapter{};
    std::map<std::string,std::string> builds;
    std::string rom, settings, eeprom, data, executable;
    bool acceptsDataRoot{};
    std::wstring project;
    std::string Program(std::string_view target) const;
};
using Providers = std::vector<Provider>;
const Providers& BundledProviders();
const Provider& BundledProvider(std::string_view edition, Adapter adapter);
struct LocalEdition {
    std::string id, title, name, platform, dataDir, marker;
    fs::path cover;
};
struct Registry {
    Providers providers;
    std::vector<LocalEdition> editions;
    const LocalEdition* Find(std::string_view id) const;
};
// The Linux entry point initializes this before the first catalogue lookup.
// Game string_views and library rows borrow its storage for the process lifetime.
inline Registry nativeRegistry;
Registry ReadRegistry(const fs::path& root, std::span<const Game> games);
const Provider* NativeChoice(const Providers& providers, const Ini& config, std::string_view edition, bool externalOnly=false);
#if defined(__aarch64__)
inline constexpr auto kLinuxTarget="linux-arm64";
#else
inline constexpr auto kLinuxTarget="linux-x64";
#endif
}
