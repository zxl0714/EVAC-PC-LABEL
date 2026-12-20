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
    bool acceptsDataRoot{},community{},managedSaves{},playback{};
    std::wstring project;
    std::string saveFormat,replayFormat,protocol,leaderboard;
    std::string Program(std::string_view target) const;
};
using Providers = std::vector<Provider>;
std::string ProviderCommunity(const Provider& provider,const Ini& config);
inline bool CompatibleSaves(const Provider& a,const Provider& b) {
    return a.managedSaves && b.managedSaves && a.title==b.title &&
           !a.saveFormat.empty() && a.saveFormat==b.saveFormat;
}
std::string ProviderSession(const Provider& provider,const Ini& config,const fs::path& root,
                            std::string_view watch={});
const Providers& BundledProviders();
const Provider& BundledProvider(std::string_view edition, Adapter adapter);
struct Tip {
    std::string edition,mode;
    std::map<std::string,std::string> text;
};
struct LocalEdition {
    std::string id, title, name, platform, dataDir, marker;
    fs::path cover;
    std::vector<Tip> tips;
};
struct Registry {
    Providers providers;
    Providers bundled;
    std::vector<LocalEdition> editions;
    const LocalEdition* Find(std::string_view id) const;
};
// The launcher entry point initializes this before the first catalogue lookup.
// Game string_views and library rows borrow its storage for the process lifetime.
inline Registry nativeRegistry;
inline const Providers& ActiveBundled() {
    return nativeRegistry.bundled.empty()?BundledProviders():nativeRegistry.bundled;
}
inline constexpr std::string_view kCatalogueUrl="https://raw.githubusercontent.com/zxl0714/EVAC-PC-LABEL/main/registry/providers.json";
std::string CatalogueUrl(const fs::path& root);
Registry ReadRegistry(const fs::path& root, std::span<const Game> games,std::string_view online={});
const Provider* NativeChoice(const Providers& providers, const Ini& config, std::string_view edition, bool externalOnly=false);
#ifdef _WIN32
inline constexpr auto kProviderKey="windows_provider";
inline constexpr auto kProviderTarget="windows-x64";
#else
inline constexpr auto kProviderKey="linux_provider";
#if defined(__aarch64__)
inline constexpr auto kProviderTarget="linux-arm64";
#else
inline constexpr auto kProviderTarget="linux-x64";
#endif
#endif
}
