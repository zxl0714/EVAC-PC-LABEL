#include "launcher/sdoj_recomp.h"
#include "third_party/rexglue/thirdparty/tomlplusplus/toml.hpp"
#include <cstdlib>
#include <fstream>
#ifdef _WIN32
#include <algorithm>
#include <QFile>
#include <QSaveFile>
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

#ifdef _WIN32
fs::path SdojCompatibleExecutable(const fs::path& root,const fs::path& program) {
#ifdef EVAC_SDOJ_RUNTIME_SHA256
  // Exact Windows v1.51.4 release. Never mix a patched SDK with unknown modules.
  static constexpr struct { const char* name; const char* hash; } files[]={
    {"DoDonPachi SaiDaiOuJou.exe","8355f1d553ec687b8cf66e192bae758533d5cd5ab4c40a36b655b54e18992ff1"},
    {"saidaioujou_recomp_tu1_CA022100.dll","224f342532afa666f35503ee8ab4a9a3f610b4c64182420fbad24a9fe554e02f"},
    {"saidaioujou_recomp_tu1_CA022110.dll","8f63d16cd3485aae54cdc2e447ca953574957aa271090189a08afda3918c0fe1"},
    {"TracyClient.dll","28aec4a8032cf5988e5a8b3e997b833d87f0797889c72ea7549daa360ac0da70"},
    {"msvcp140.dll","639342ea9a67c0009122238ce070a8257e2e04d367d627509fec29f8442afb42"},
    {"msvcp140_atomic_wait.dll","d759dd381bdbd6142372de4cb57acc382e1b80c106b7414a408816564ee1eb6a"},
    {"vcruntime140.dll","19c293ac482fdb882cd29d2b0e6d807419efdcada04068f03e5723670895e17d"},
    {"vcruntime140_1.dll","a253a12e4a8e9e23ebfe0ced829f7751e4f42c60066986bf20515ced8dcc68cd"},
  };
  try {
    const auto source=program.parent_path();
    if(program.filename()!=files[0].name ||
       Sha256(source/"rexruntime.dll")!="f37fa2589589b03f914a32264ae3874bd3c840b140ca7eec28b022771278929e")return {};
    for(const auto& file:files)
      if(Sha256(source/file.name)!=file.hash)return {};

    const auto module=GetModuleHandleW(nullptr);
    const auto resource=FindResourceW(module,MAKEINTRESOURCEW(18080),MAKEINTRESOURCEW(10));
    if(!resource)return {};
    const auto bytes=SizeofResource(module,resource);
    const auto data=static_cast<const char*>(LockResource(LoadResource(module,resource)));
    if(!data || !bytes)return {};

    fs::path cache=root;
    for(const auto& part:fs::path("cache/sdoj-recomp/1.51.4-" EVAC_SDOJ_RUNTIME_SHA256)) {
      cache/=part;
      if(IsLinkedPath(cache))return {};
      fs::create_directory(cache);
    }
    // Do not load extra DLLs or follow redirects in a pre-existing cache.
    for(const auto& entry:fs::directory_iterator(cache)) {
      const auto name=entry.path().filename();
      if(IsLinkedPath(entry.path()) || !entry.is_regular_file() ||
         (name!="rexruntime.dll" && std::ranges::none_of(files,[&](const auto& f){return name==f.name;})))
        return {};
    }
    auto ensure=[&](const char* name,const char* hash,const char* payload=nullptr) {
      const auto path=cache/name;
      if(fs::exists(path) && Sha256(path)==hash)return true;
      QSaveFile output(QString::fromStdWString(path.native()));
      if(!output.open(QIODevice::WriteOnly))return false;
      if(payload) {
        if(output.write(payload,bytes)!=bytes)return false;
      } else {
        QFile input(QString::fromStdWString((source/name).native()));
        if(!input.open(QIODevice::ReadOnly))return false;
        if(output.write(input.readAll())!=input.size())return false;
      }
      return output.commit() && Sha256(path)==hash;
    };
    if(!ensure("rexruntime.dll",EVAC_SDOJ_RUNTIME_SHA256,data))return {};
    for(const auto& file:files)if(!ensure(file.name,file.hash))return {};
    return cache/program.filename();
  } catch(const std::exception&) {
    // Optional compatibility cache may be read-only or unavailable.
  }
#endif
  return {};
}
#endif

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
