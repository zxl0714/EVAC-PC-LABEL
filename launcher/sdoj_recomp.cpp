#include "launcher/sdoj_recomp.h"
#include "third_party/rexglue/thirdparty/tomlplusplus/toml.hpp"
#include <cstdlib>
#include <fstream>
#ifdef _WIN32
#include <Windows.h>
#include <Xinput.h>
#include <hidusage.h>
#include <memory>
#include <type_traits>
#include <vector>
#endif

namespace cave::launcher {
bool SharedSdojSave(const Ini& ini) {
  const auto* value=ini.Get("game.sdoj","shared_save_copy");
  return value && value->text=="true";
}

std::string_view LaunchProfile(const fs::path& root,const Ini& ini,const Game& game,
                               std::string_view profile,const fs::path& data,bool sessionHeld) {
  if(game.id!="sdoj" || profile!="default" || !SharedSdojSave(ini))return profile;
  constexpr std::string_view shared="evac-eandis-v1";
  const auto source=Paths(root,game.id,data.empty()?ini.DataDirectory(game):data);
  const auto target=Paths(root,game.id,source.data,shared);
  ValidateOutputs(source);
  ValidateOutputs(target);
  const auto base=source.root/"user-data"/"sdoj";
  if(IsLinkedPath(base.parent_path()) || IsLinkedPath(base) || IsLinkedPath(base/"default") ||
     IsLinkedPath(base/FromUtf8(shared)))throw std::runtime_error("Cannot share a linked profile");
  // Never merge two profiles. Publish a complete, separate copy once, under the game lock.
  if(!fs::is_directory(target.profile)) {
    std::optional<GameSession> session;
    if(!sessionHeld)session.emplace(root);
    const auto staging=base/"evac-eandis-v1-partial";
    ValidateOutputs(Paths(root,game.id,source.data,"evac-eandis-v1-partial"));
    fs::create_directories(base);
    if(!fs::create_directory(staging))throw std::runtime_error("Incomplete SDOJ save copy exists");
    try {
      if(fs::exists(source.profile)) {
        for(const auto& entry:fs::recursive_directory_iterator(source.profile)) {
          const auto& path=entry.path();
          if(IsLinkedPath(path))throw std::runtime_error("Cannot copy linked save files");
          const auto relative=path.lexically_relative(source.profile);
          if(relative==".profile.lock")continue;
          if(entry.is_directory())fs::create_directory(staging/relative);
          else if(entry.is_regular_file())fs::copy_file(path,staging/relative);
          else throw std::runtime_error("Unsupported SDOJ save file");
        }
      }
      fs::rename(staging,target.profile);
    } catch(...) {
      std::error_code ignored;
      fs::remove_all(staging,ignored);
      throw;
    }
  }
  return shared;
}

std::string DetectSdojInputBackend() {
#ifdef _WIN32
  // Probe once per launch. Keep SDL available even if XInput is missing.
  std::unique_ptr<std::remove_pointer_t<HMODULE>,decltype(&FreeLibrary)> dll(
      LoadLibraryExW(L"xinput1_4.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32),FreeLibrary);
  if(!dll)return "sdl";
  const auto capabilities=reinterpret_cast<decltype(&XInputGetCapabilities)>(
      GetProcAddress(dll.get(),"XInputGetCapabilities"));
  if(!capabilities)return "sdl";
  SdojControllers devices;
  for(DWORD slot=0;slot<XUSER_MAX_COUNT;++slot) {
    XINPUT_CAPABILITIES caps{};
    const auto result=capabilities(slot,0,&caps);
    if(result==ERROR_DEVICE_NOT_CONNECTED)continue;
    if(result!=ERROR_SUCCESS)return "sdl";
    devices.AddXInput(caps.SubType==XINPUT_DEVSUBTYPE_GAMEPAD);
  }
  if(!devices.xinput_pads || devices.needs_sdl)return "sdl";

  // Check for additional HID controllers. As in SDL's Windows driver, IG_
  // identifies the HID interface of an XInput device. Ignore mice and keyboards.
  UINT count{};
  if(GetRawInputDeviceList(nullptr,&count,sizeof(RAWINPUTDEVICELIST))!=0)return "sdl";
  std::vector<RAWINPUTDEVICELIST> list(count);
  if(count && GetRawInputDeviceList(list.data(),&count,sizeof(RAWINPUTDEVICELIST))!=list.size())return "sdl";
  for(const auto& item:list) {
    if(item.dwType!=RIM_TYPEHID)continue;
    RID_DEVICE_INFO info{};
    UINT size=info.cbSize=sizeof(info);
    if(GetRawInputDeviceInfoW(item.hDevice,RIDI_DEVICEINFO,&info,&size)==UINT(-1))return "sdl";
    if(info.hid.usUsagePage!=HID_USAGE_PAGE_GENERIC)continue;
    const auto usage=info.hid.usUsage;
    if(usage==HID_USAGE_GENERIC_JOYSTICK || usage==HID_USAGE_GENERIC_MULTI_AXIS_CONTROLLER)return "sdl";
    if(usage!=HID_USAGE_GENERIC_GAMEPAD)continue;
    std::array<wchar_t,1024> path{};
    size=static_cast<UINT>(path.size());
    const auto length=GetRawInputDeviceInfoW(item.hDevice,RIDI_DEVICENAME,path.data(),&size);
    if(!length || length>path.size())return "sdl";
    devices.AddHid({path.data(),length});
  }
  return devices.Backend();
#else
  return "sdl";
#endif
}

bool SdojRecompHasRenderScale(const fs::path& directory) {
  for(const auto* key:{"REX_RESOLUTION_SCALE","REX_DRAW_RESOLUTION_SCALE_X","REX_DRAW_RESOLUTION_SCALE_Y"})
    if(const auto* value=std::getenv(key);value && *value)return true;
  std::ifstream file(directory/"saidaioujou_recomp_tu1.toml",std::ios::binary);
  if(!file)return false;
  try {
    const auto config=toml::parse(file);
    return config.contains("resolution_scale") || config["resolution"]["scale"] ||
           config.contains("draw_resolution_scale_x") || config.contains("draw_resolution_scale_y") ||
           config["draw_resolution"]["scale_x"] || config["draw_resolution"]["scale_y"] ||
           config["draw"]["resolution_scale_x"] || config["draw"]["resolution_scale_y"];
  } catch(const toml::parse_error&) {
    return true;
  }
}

bool SdojRecompHasInputBackend(const fs::path& directory) {
  if(const auto* backend=std::getenv("REX_INPUT_BACKEND");backend && *backend)return true;
  std::ifstream file(directory/"saidaioujou_recomp_tu1.toml",std::ios::binary);
  if(!file)return false;
  try {
    const auto config=toml::parse(file);
    // REX flattens tables using underscores, so these name the same cvar.
    return config["input_backend"].is_string() || config["input"]["backend"].is_string();
  } catch(const toml::parse_error&) {
    return false;
  }
}
}
