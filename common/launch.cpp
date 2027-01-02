#include "common/launch.h"
#include "common/controller_bindings.h"
#include "common/verification_cache.h"
#include <chrono>
#include <cstdio>
#include "common/settings.h"
#include "common/config_update.h"
#include "common/title_update.h"
#include <Windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace cave {
namespace {
[[noreturn]] void WinError(const char* operation) {
  throw std::runtime_error(std::string(operation)+" (Windows error "+std::to_string(GetLastError())+")");
}
std::wstring SessionName(const fs::path& requested) {
  // Preserve this existing game-session namespace across the product rename.
  return L"Local\\CavePCCollection.Game.v1."+CollectionIdentity(requested);
}
std::wstring GameEnvironment(const LaunchSpec& spec) {
  if(spec.controller_mapping_hint.empty() && !spec.request_windows_dpi_awareness && spec.community_context.empty())return {};
  struct Environment {
    wchar_t* data=GetEnvironmentStringsW();
    ~Environment(){if(data)FreeEnvironmentStringsW(data);}
  } environment;
  if(!environment.data)WinError("Read launch environment");
  constexpr std::wstring_view mapping_name=L"SDL_GAMECONTROLLERCONFIG=", layer_name=L"__COMPAT_LAYER=";
  constexpr std::wstring_view community_name=L"EVAC_COMMUNITY_V1=";
  std::wstring context(community_name);
  std::wstring mapping(mapping_name), layer(layer_name);
  const auto starts_with_name=[](std::wstring_view entry,std::wstring_view name) {
    return entry.size()>=name.size() && CompareStringOrdinal(entry.data(),int(name.size()),name.data(),int(name.size()),TRUE)==CSTR_EQUAL;
  };
  std::vector<std::wstring_view> entries;
  for(auto* next=environment.data;*next;) {
    const std::wstring_view entry(next);
    if(!spec.community_context.empty() && starts_with_name(entry,community_name)) {
      next+=entry.size()+1;
      continue;
    }
    if(!spec.controller_mapping_hint.empty() && starts_with_name(entry,mapping_name)) {
      if(entry.size()>mapping_name.size()) {mapping.append(entry.substr(mapping_name.size()));mapping+=L'\n';}
    } else if(spec.request_windows_dpi_awareness && starts_with_name(entry,layer_name)) {
      layer.append(entry.substr(layer_name.size()));
    } else entries.push_back(entry);
    next+=entry.size()+1;
  }
  if(!spec.controller_mapping_hint.empty()) {
    mapping+=FromUtf8(spec.controller_mapping_hint).native();
    entries.push_back(mapping);
  }
  if(spec.request_windows_dpi_awareness) {
    // Honor explicit DPI compatibility settings inherited from the player.
    if(FindStringOrdinal(FIND_FROMSTART,layer.c_str(),int(layer.size()),L"DPI",3,TRUE)<0) {
      if(layer.size()>layer_name.size())layer+=L' ';
      layer+=L"HIGHDPIAWARE";
    }
    entries.push_back(layer);
  }
  if(!spec.community_context.empty()) {
    context+=FromUtf8(spec.community_context).native();
    entries.push_back(context);
  }
  std::sort(entries.begin(),entries.end(),[](auto a,auto b) {
    return CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_LESS_THAN;
  });
  std::wstring block;
  for(auto entry:entries){block.append(entry);block+=L'\0';}
  block+=L'\0';
  return block;
}
void VerifyRuntime(const Game& game,const fs::path& root,VerificationCache& cache) {
  const auto certificate="runtime/games/"+std::string(game.id)+"/runtime-manifest.ini";
  const auto ini=Ini::Load(DataChild(root,certificate));
  const auto identity=ini.Get("runtime","game"), contract=ini.Get("runtime","contract");
  if (!identity || identity->text!=game.id || !contract || contract->text!="1")
    throw std::runtime_error("Missing or incompatible runtime manifest; rebuild the selected game");
  size_t expected_count=0,actual_count=0;
  for (const auto& [address,value]:ini.Values()) if (address.first=="files") ++actual_count;
  constexpr std::string_view repair="Close the launcher and all games, then extract the complete program ZIP again and replace existing files.";
  for (const auto name:game.runtime_files) {
    if (name==certificate) continue;
    ++expected_count;
    const auto entry=ini.Get("files",name);
    if (!entry || entry->text.size()!=64)
      throw std::runtime_error("Runtime manifest is incomplete: "+certificate+" ("+std::string(name)+"). "+std::string(repair));
    const auto path=DataChild(root,name);
    const auto actual=cache.Digest(path);
    if (actual!=entry->text)
      throw std::runtime_error("Runtime component differs from its verified build: "+Utf8(path)+"\n"+
                               std::string(repair)+"\nExpected SHA-256: "+entry->text+"\nInstalled SHA-256: "+actual);
  }
  if (actual_count!=expected_count) throw std::runtime_error("Runtime manifest has unexpected components");
}

}

std::wstring QuoteArgument(std::wstring_view argument) {
  std::wstring result=L"\"";
  size_t slashes=0;
  for (const auto character:argument) {
    if (character==L'\\') {++slashes;continue;}
    if (character==L'\"') {result.append(slashes*2+1,L'\\');result+=character;}
    else {result.append(slashes,L'\\');result+=character;}
    slashes=0;
  }
  result.append(slashes*2,L'\\');
  result+=L'\"';
  return result;
}
LaunchSpec PrepareLaunch(const Game& game,const fs::path& root,const Ini& ini,std::string_view profile,const fs::path& override_data) {
  if (game.coming_soon || !game.integrated) throw std::runtime_error("This game is not integrated yet");
  if (game.backend!="xbox360" && game.backend!="ps4" && game.backend!="ps2") throw std::runtime_error("The selected runtime backend is not integrated yet");
  (void)ResolveSettings(ini,game.id);
  LaunchSpec result;
  result.game=game.id;
  result.controller_mapping_hint=ControllerMappingHint(ini,game.id);
  result.paths=Paths(root,game.id,override_data.empty()?ini.DataDirectory(game):override_data,profile);
  ValidateOutputs(result.paths);
  VerificationCache cache(result.paths.root);
  const auto started=std::chrono::steady_clock::now();
  const auto inspection=InspectLaunchData(game,result.paths.root,result.paths.data,CheckLevel::Full,cache);
  const auto data_done=std::chrono::steady_clock::now();
  if (inspection.state!="ready") {
    auto reason=inspection.reason;
    if (!inspection.problems.empty()) reason+=" / "+inspection.problems.front();
    if (!inspection.missing_runtime.empty()) reason+=" / "+inspection.missing_runtime.front();
    throw std::runtime_error(reason);
  }
  VerifyRuntime(game,result.paths.root,cache);
  const auto runtime_done=std::chrono::steady_clock::now();
  char measurement[320]{};
  std::snprintf(measurement,sizeof(measurement),"game=%.*s data_ms=%.3f runtime_ms=%.3f cache_hits=%llu reads=%llu bytes=%llu",
      int(game.id.size()),game.id.data(),std::chrono::duration<double,std::milli>(data_done-started).count(),
      std::chrono::duration<double,std::milli>(runtime_done-data_done).count(),cache.hits,cache.reads,cache.bytes_read);
  result.verification=measurement;
  result.configuration=ConfigPath(result.paths.root);
  const auto executable = game.title_update && inspection.variant == game.title_update->id
      ? game.title_update->executable : game.executable;
  result.executable=DataChild(result.paths.root,executable);
  result.arguments={L"--collection_root="+result.paths.root.native(),L"--game_id="+FromUtf8(game.id).native(),L"--launch_contract=1",
                    L"--game_data_root="+result.paths.data.native(),L"--user_data_root="+result.paths.profile.native()};
  return result;
}
GameSession::GameSession(const fs::path& root) {
  const auto name=SessionName(root);
  HANDLE handle=CreateMutexW(nullptr,FALSE,name.c_str());
  if (!handle) WinError("Create game session lock");
  const auto wait=WaitForSingleObject(handle,0);
  if (wait!=WAIT_OBJECT_0 && wait!=WAIT_ABANDONED) {
    CloseHandle(handle);
    throw std::runtime_error("A game is already running from this collection");
  }
  handle_=handle;
}
GameSession::~GameSession() {if (handle_) {ReleaseMutex(handle_);CloseHandle(handle_);}}
bool GameIsRunning(const fs::path& root) {
  HANDLE handle=OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,SessionName(root).c_str());
  if (!handle) {if (GetLastError()==ERROR_FILE_NOT_FOUND) return false;WinError("Inspect game session lock");}
  const auto wait=WaitForSingleObject(handle,0);
  if (wait==WAIT_OBJECT_0 || wait==WAIT_ABANDONED) ReleaseMutex(handle);
  CloseHandle(handle);
  if (wait==WAIT_FAILED) WinError("Inspect game session lock");
  return wait==WAIT_TIMEOUT;
}
ChildProcess::~ChildProcess() {if (handle_) CloseHandle(handle_);}
ChildProcess::ChildProcess(ChildProcess&& other) noexcept:handle_(std::exchange(other.handle_,nullptr)),pid_(std::exchange(other.pid_,0)){}
ChildProcess& ChildProcess::operator=(ChildProcess&& other) noexcept {
  if (this!=&other) {if(handle_)CloseHandle(handle_);handle_=std::exchange(other.handle_,nullptr);pid_=std::exchange(other.pid_,0);}return *this;
}
std::optional<unsigned long> ChildProcess::ExitCode() const {
  if (!handle_) return 0;
  if (WaitForSingleObject(handle_,0)==WAIT_TIMEOUT) return {};
  DWORD code{};if (!GetExitCodeProcess(handle_,&code)) WinError("Read game exit code");return code;
}
uint64_t ChildProcess::CreationTime() const noexcept {
  FILETIME created{},exited{},kernel{},user{};
  return handle_ && GetProcessTimes(handle_,&created,&exited,&kernel,&user)
      ? (uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime : 0;
}
std::optional<uint64_t> ChildProcess::WriteOperations() const noexcept {
  IO_COUNTERS counters{};
  if(!handle_ || !GetProcessIoCounters(handle_,&counters))return {};
  return counters.WriteOperationCount;
}
bool ChildProcess::Terminate(unsigned long code) const noexcept {
  return handle_ && WaitForSingleObject(handle_,0)==WAIT_TIMEOUT && TerminateProcess(handle_,code);
}
bool ChildProcess::RequestedWindowClose(const fs::path& root,std::string_view game,unsigned long code) const {
  // 27 is not generally a successful exit. Only accept this backend's explicit
  // presentation-cleanup receipt, bound to this process's PID AND birth time.
  if (!handle_ || (game!="ketsui" && game!="daioujou" && game!="esprade" && game!="feveron" && game!="garegga") || code!=27) return false;
  try {
    const auto created=CreationTime();
    if (!created) return false;
    const auto birth=std::to_string(created);
    const auto logs=DataChild(root,"logs/"+std::string(game));
    if (!fs::is_directory(logs)) return false;
    for (const auto& item:fs::directory_iterator(logs)) {
      const auto name=Utf8(item.path().filename());
      if (!name.starts_with("run-") || !name.ends_with("Z-"+std::to_string(pid_))) continue;
      const auto receipt=DataChild(logs,name+"/exit.ini");
      if (!fs::is_regular_file(receipt)) continue;
      const auto ini=Ini::Load(receipt);
      auto matches=[&](std::string_view key,std::string_view value) {const auto entry=ini.Get("exit",key);return entry && entry->text==value;};
      if (matches("game",game) && matches("pid",std::to_string(pid_)) && matches("process_created",birth) &&
          matches("code","27") && matches("reason","window_close_requested") && matches("presentation_cleanup_complete","true") &&
          matches("guest_finalizers_run","false") && matches("host_cleanup_complete","false")) return true;
    }
  } catch (...) { /* Missing/invalid evidence remains an abnormal exit. */ }
  return false;
}
void ChildProcess::Wait() const {if (handle_ && WaitForSingleObject(handle_,INFINITE)==WAIT_FAILED) WinError("Wait for game process");}
ChildProcess StartGame(const LaunchSpec& spec,const fs::path& working_directory) {
  if (GameIsRunning(spec.paths.root)) throw std::runtime_error("A game is already running from this collection");
  STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
  auto environment=GameEnvironment(spec);
  auto create=[&](const fs::path& program,const fs::path& directory,bool adapted) {
    std::wstring command=QuoteArgument(program.native());
    for(const auto& argument:spec.arguments)command+=L" "+QuoteArgument(argument);
    if(adapted)for(const auto& argument:spec.compatibility_arguments)command+=L" "+QuoteArgument(argument);
    if(command.size()>=32767) {
      if(adapted)return false;
      throw std::runtime_error("Game command line is too long");
    }
    return CreateProcessW(program.c_str(),command.data(),nullptr,nullptr,FALSE,
                          CREATE_NO_WINDOW|CREATE_UNICODE_ENVIRONMENT,
                          environment.empty()?nullptr:environment.data(),directory.c_str(),
                          &startup,&process)!=FALSE;
  };
  // Retry only a failed CreateProcess, never a game which has started.
  const bool adapted=!spec.compatibility_executable.empty() &&
                     create(spec.compatibility_executable,spec.executable.parent_path(),true);
  if(!adapted && !create(spec.executable,working_directory.empty()?spec.paths.root:working_directory,false))
    WinError("Start selected game");
  CloseHandle(process.hThread);
  return ChildProcess(process.hProcess,process.dwProcessId);
}
}  // namespace cave
