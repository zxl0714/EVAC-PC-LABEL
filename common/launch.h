#pragma once
#include "common/paths.h"
#include "common/ini.h"
#include <memory>
#include <optional>

namespace cave {
std::wstring QuoteArgument(std::wstring_view argument);
struct LaunchSpec {
  std::string game;
  GamePaths paths;
  fs::path executable,configuration;
  std::vector<fs::path::string_type> arguments;
  std::string verification;
  std::string controller_mapping_hint;
  bool request_windows_dpi_awareness{};
  std::string community_context{};
#ifdef _WIN32
  // Optional provider-specific executable. The original working directory and
  // base arguments remain valid if Windows cannot create the adapted process.
  fs::path compatibility_executable{};
  std::vector<std::wstring> compatibility_arguments{};
#endif
};
// Prepare optional title updates for a player launch, then inspect the result.
Inspection InspectLaunchData(const Game& game, const fs::path& root, const fs::path& data,
                             CheckLevel level, VerificationCache& cache);
LaunchSpec PrepareLaunch(const Game& game,const fs::path& root,const Ini& ini,
                         std::string_view profile="default",const fs::path& data_override={});
void SetDataDirectory(const fs::path& root,const Game& game,const fs::path& data);

class GameSession final {
 public:
  explicit GameSession(const fs::path& root);
  ~GameSession();
  GameSession(const GameSession&)=delete;
  GameSession& operator=(const GameSession&)=delete;
 private:
  void* handle_{};
};
bool GameIsRunning(const fs::path& root);

class ChildProcess final {
 public:
  ChildProcess()=default;
  ChildProcess(void* handle,unsigned long pid):handle_(handle),pid_(pid){}
  ~ChildProcess();
  ChildProcess(ChildProcess&& other) noexcept;
  ChildProcess& operator=(ChildProcess&& other) noexcept;
  ChildProcess(const ChildProcess&)=delete;
  ChildProcess& operator=(const ChildProcess&)=delete;
  std::optional<unsigned long> ExitCode() const;
  uint64_t CreationTime() const noexcept;
  std::optional<uint64_t> WriteOperations() const noexcept;
  bool Terminate(unsigned long code) const noexcept;
  bool RequestedWindowClose(const fs::path& root,std::string_view game,unsigned long code) const;
  unsigned long pid() const {return pid_;}
  void Wait() const;
 private:
  void* handle_{};
  unsigned long pid_{};
};
ChildProcess StartGame(const LaunchSpec& spec,const fs::path& working_directory={});
}  // namespace cave
