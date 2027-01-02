#pragma once
#include "launcher/sdoj_project.h"
#include "launcher/provider_data.h"
#include "launcher/external_program.h"
#include "common/controller_bindings.h"
#include "common/launch.h"
#include "common/settings.h"
#include "common/verification_cache.h"
#include <array>
#include <stdexcept>

namespace cave::launcher {
bool SharedSdojSave(const Ini& ini);
std::string_view LaunchProfile(const fs::path& root,const Ini& ini,const Game& game,
                               std::string_view profile,const fs::path& data,bool sessionHeld=false);
bool SdojRecompHasRenderScale(const fs::path& directory);
bool SdojRecompHasInputBackend(const fs::path& directory);
std::string DetectSdojInputBackend();

#ifdef _WIN32
fs::path SdojCompatibleExecutable(const fs::path& root,const fs::path& program);
constexpr unsigned SdojAutoScale(unsigned width,unsigned height) {
  return width>=3840 && height>=2160 ? 3u : width>=2560 && height>=1440 ? 2u : 1u;
}

// Windows can expose the same controller through XInput and Raw Input.
struct SdojControllers {
  unsigned xinput_pads{},hid_pads{};
  bool needs_sdl{};
  void AddXInput(bool gamepad) {
    if(gamepad)++xinput_pads;
    else needs_sdl=true;
  }
  void AddHid(std::wstring_view path) {
    ++hid_pads;
    if(!path.contains(L"IG_"))needs_sdl=true;
  }
  std::string Backend() const {
    return !needs_sdl && xinput_pads && hid_pads<=xinput_pads?"xinput":"sdl";
  }
};

inline std::string SdojInputBackend(const Ini& ini) {
  const auto* choice=ini.Get("game.sdoj","eandis_input_backend");
  if(choice && (choice->text=="xinput" || choice->text=="sdl"))return choice->text;
  return {};
}
#endif

inline fs::path SdojRecompExecutable(const fs::path& root) {
  return ExternalProgram(root,SdojProvider().executable);
}

inline std::string RecompKey(const Binding& binding) {
  if(binding.keys.empty())return {};
  switch(binding.keys.front()) {
    case 0x0D:return "Return";
    case 0x1B:return "Escape";
    case 0xBA:return "Semicolon";
    case 0xBB:return "Plus";
    case 0xDB:return "LBracket";
    case 0xDD:return "RBracket";
    case 0xDE:return "Quote";
    default:return KeyName(binding.keys.front());
  }
}

struct SdojDesktop { unsigned width{}, height{}; };

inline LaunchSpec PrepareSdojRecomp(const fs::path& root,const Ini& ini,const fs::path& data_override,
                                    unsigned display_dpi,std::string_view profile="default",
                                    SdojDesktop desktop={}) {
  const auto& game=FindGame("sdoj");
  if(!PackageIncludesGame(root,game.id))throw std::runtime_error("This build does not include this game");
  LaunchSpec launch;
  launch.game=game.id;
  launch.executable=SdojRecompExecutable(root);
  // Upstream Windows releases omit a DPI manifest. Request native pixels for
  // this process so Windows does not bitmap-scale the entire fullscreen frame.
  launch.request_windows_dpi_awareness=true;
  if(!fs::is_regular_file(launch.executable))throw std::runtime_error("SDOJ-Recomp executable is missing");
  launch.paths=Paths(root,game.id,data_override.empty()?ini.DataDirectory(game):data_override);
  launch.controller_mapping_hint=ControllerMappingHint(ini,game.id);

  const auto settings=ResolveSettings(ini,game.id);
  // Only windowed SDL dimensions are logical. In fullscreen use the
  // current display mode, independent of the saved window preset.
  const auto dpi=display_dpi ? display_dpi : 96u;
  const auto logical=[dpi](unsigned pixels) {return (pixels*96u+dpi/2)/dpi;};
  if(!settings.fullscreen)
    desktop={logical(settings.window_width),logical(settings.window_height)};
  else if(!desktop.width || !desktop.height)
    desktop={settings.window_width,settings.window_height};
  const auto add=[&](std::string argument){launch.arguments.push_back(FromUtf8(argument).native());};
  // Only an explicit launcher override takes precedence over upstream settings.
#ifdef _WIN32
  // Keep the provider path for setup, configuration, saves and the working
  // directory. Never request scaled rendering on an unverified runtime (#80).
  const unsigned scale=settings.fullscreen?SdojAutoScale(desktop.width,desktop.height):1u;
  const bool manual=SdojRecompHasRenderScale(launch.executable.parent_path());
  if(scale>1 || manual) {
    launch.compatibility_executable=SdojCompatibleExecutable(root,launch.executable);
    if(!launch.compatibility_executable.empty() && scale>1 && !manual)
      launch.compatibility_arguments.push_back(L"--resolution_scale="+std::to_wstring(scale));
  }
  const auto backend=SdojInputBackend(ini);
  if(!backend.empty())add("--input_backend="+backend);
  else
#endif
  if(!SdojRecompHasInputBackend(launch.executable.parent_path()))
    add("--input_backend="+DetectSdojInputBackend());
  add(settings.fullscreen?"--fullscreen=true":"--fullscreen=false");
  add("--window_width="+std::to_string(desktop.width));
  add("--window_height="+std::to_string(desktop.height));
  constexpr std::array keys{"up","down","left","right","shot","bomb","rapid_shot","extra"};
  for(size_t index=0;index<keys.size();++index) {
    add(std::string("--keyboard_p1_")+keys[index]+"="+RecompKey(settings.keyboard[index]));
    const auto& second=settings.keyboard_p2[index];
    if(second.line)add(std::string("--keyboard_p2_")+keys[index]+"="+RecompKey(second));
  }
  if(settings.keyboard_p2[9].line)add("--keyboard_p2_back="+RecompKey(settings.keyboard_p2[9]));

  // A separately configured Recomp directory is not an EVAC disc image.
  auto separate=data_override.empty()?ProviderDataOverride(SdojProvider(),root,ini):fs::path{};
  // Explicitly sharing data is safe for the optical TU that both players support.
  // Otherwise upstream uses its own prepared data and first-run setup, including GoD.
  bool sharedDisc=false;
  if(separate.empty() && fs::is_regular_file(launch.paths.data/"default.xex")) {
    VerificationCache cache(root);
    const auto data=InspectLaunchData(game,root,launch.paths.data,CheckLevel::Programs,cache);
    if(data.variant==game.title_update->id &&
       (data.data_state==DataState::Verified || data.data_state==DataState::Unverified)) {
      add("--game_data_root="+Utf8(data.data_dir));
      sharedDisc=true;
    }
  }
  if(!sharedDisc && separate.empty() && data_override.empty() &&
     !fs::is_regular_file(launch.executable.parent_path()/"game_data"/"default.xex"))
    separate=OtherCollectionData(SdojProvider(),root,ini);
  if(!separate.empty()) {
    if(!fs::is_regular_file(separate/"default.xex"))throw std::runtime_error("Missing default.xex in "+Utf8(separate));
    launch.paths=Paths(root,game.id,separate);
    ValidateOutputs(launch.paths);
    add("--game_data_root="+Utf8(separate));
  }
  if(SharedSdojSave(ini)) {
    if(profile!="default")throw std::runtime_error("Shared SDOJ saves require the default profile");
    launch.paths=Paths(root,game.id,launch.paths.data,LaunchProfile(root,ini,game,profile,launch.paths.data,true));
    add("--user_data_root="+Utf8(launch.paths.profile));
  }
  return launch;
}
}  // namespace cave::launcher
