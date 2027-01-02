#pragma once
#include "common/catalogue.h"
#include "common/config_update.h"
#include "common/launch.h"
#include "dodonpachi_data.h"
#include "external_program.h"
#include "provider_registry.h"
#include <array>

namespace cave::launcher {
struct ArcadeRecomp {
  Game game;
  std::wstring_view project, project_name;
  std::string_view rom, settings, eeprom;
  const wchar_t* setup_title;
  const wchar_t* rom_hint;
  const wchar_t* edition;
};

inline const auto& ArcadeRecomps() {
  static const auto& don=BundledProvider("donpachi",Adapter::Arcade);
  static const auto& ddon=BundledProvider("dodonpachi",Adapter::Arcade);
  static const auto& esp=BundledProvider("esprade-arcade",Adapter::Arcade);
  static const std::array games{
    ArcadeRecomp{
      {.id="donpachi", .name="DonPachi", .backend="arcade", .data_dir="game-data/donpachi",
       .executable=don.executable, .integrated=false, .coming_soon=false,
       .files={}, .runtime_files={}, .community_supported=false, .name_japanese="首領蜂"},
      don.project, L"DonPachi Recomp",
      don.rom,don.settings,don.eeprom,
      L"安装首領蜂",L"请放置 donpachi.zip（美版）",L"街机美版 · 1995"},
    ArcadeRecomp{
      {.id="dodonpachi", .name="DoDonPachi", .backend="arcade", .data_dir="game-data/dodonpachi",
       .executable=ddon.executable, .integrated=false, .coming_soon=false,
       .files={}, .runtime_files={}, .community_supported=false, .name_japanese="怒首領蜂"},
      ddon.project, L"DoDonPachi Recomp",
      ddon.rom,ddon.settings,ddon.eeprom,
      L"安装怒首領蜂",L"请选择国际版或日版 ROM（ZIP）",L"街机国际版／日版 · 1997"},
    ArcadeRecomp{
      {.id="esprade-arcade", .name="ESP Ra.De.", .backend="arcade", .data_dir="game-data/esprade-arcade",
       .executable=esp.executable, .integrated=false, .coming_soon=false,
       .files={}, .runtime_files={}, .community_supported=false, .name_japanese="エスプレイド"},
      esp.project, L"ESP Ra.De. Recomp",
      esp.rom,esp.settings,esp.eeprom,
      L"安装街机版 ESP Ra.De.",L"请选择国际版或日版 ROM（ZIP）",L"街机国际版／日版 · 1998"}
  };
  return games;
}

inline const ArcadeRecomp* FindArcadeRecomp(std::string_view id) {
  for(const auto& arcade:ArcadeRecomps())if(arcade.game.id==id)return &arcade;
  return nullptr;
}

// Built-in runtimes and their data manifests are certified separately.
inline std::span<const Game> LauncherCatalogue() {
  static const auto games=[] {
    const auto native=Catalogue();
    std::vector<Game> all(native.begin(),native.end());
    for(const auto& arcade:ArcadeRecomps())all.push_back(arcade.game);
    for(const auto& e:nativeRegistry.editions)
      all.push_back({.id=e.id,.name=e.name,.backend="external",.data_dir=e.dataDir,.executable={},
                     .integrated=false,.coming_soon=false,.files={},.runtime_files={},.community_supported=false});
    return all;
  }();
  return games;
}

inline const Game& FindLauncherGame(std::string_view id) {
  for(const auto& game:LauncherCatalogue())if(game.id==id)return game;
  return FindGame(id);
}

inline fs::path ArcadeExecutable(const ArcadeRecomp& arcade,const fs::path& root) {
  return ExternalProgram(root,arcade.game.executable);
}

inline Inspection InspectArcadeRecomp(const ArcadeRecomp& arcade,const fs::path& root,const fs::path& data) {
  Inspection result;
  result.game=arcade.game.id;
  result.data_dir=Resolve(root,data);
  const auto program=ArcadeExecutable(arcade,root);
  const auto stem=fs::path(arcade.rom).stem().string();
  const bool ready=!FindArcadeZip(arcade.game.id,result.data_dir).empty() ||
      (arcade.game.id!="donpachi" && !fs::is_regular_file(result.data_dir) &&
       (fs::is_regular_file(program.parent_path()/(stem+".dat")) ||
        fs::is_regular_file(program.parent_path()/(stem+"_jpn.dat"))));
  result.data_state=ready?DataState::Unverified:DataState::Missing;
  if(!fs::is_regular_file(program))result.state="arcade_program_missing";
  else if(result.data_state==DataState::Missing)result.state="arcade_rom_missing";
  else result.state="needs_verification";
  return result;
}

inline LaunchSpec PrepareArcadeRecomp(const ArcadeRecomp& arcade,const fs::path& root,const Ini& ini,
                                      std::string_view profile,const fs::path& data_override={}) {
  const auto data=data_override.empty()?ini.DataDirectory(arcade.game):data_override;
  const auto inspection=InspectArcadeRecomp(arcade,root,data);
  const auto program=ArcadeExecutable(arcade,root);
  if(inspection.state=="arcade_program_missing")
    throw std::runtime_error("Install "+std::string(arcade.game.name)+" Recomp in "+Utf8(program.parent_path())+".");
  if(inspection.state=="arcade_rom_missing")
    throw std::runtime_error("Place "+std::string(arcade.rom)+" in "+Utf8(inspection.data_dir)+".");

  LaunchSpec launch;
  launch.game=arcade.game.id;
  launch.paths=Paths(root,arcade.game.id,inspection.data_dir,profile);
  ValidateOutputs(launch.paths);
  fs::create_directories(launch.paths.profile);
  launch.executable=program;
  launch.configuration=DataChild(launch.paths.profile,arcade.settings);
  ConfigureArcadeFiles(launch,DataChild(launch.paths.profile,arcade.eeprom));
  return launch;
}
inline void SetArcadeFullscreen(const LaunchSpec& launch,bool fullscreen) {
  const auto& settings=launch.configuration;
  std::optional<std::string> before;
  if(fs::exists(settings))before=Ini::ReadText(settings);
  const std::array edits{IniEdit{"window","fullscreen",fullscreen?"true":"false"}};
  UpdateIniFile(settings,before?std::optional<std::string_view>(*before):std::nullopt,edits);
}
}
