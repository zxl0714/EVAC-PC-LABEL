#pragma once
#include "provider_registry.h"
#include "update_check.h"
#include <future>

namespace cave::launcher {
std::vector<const Provider*> RegisteredProviders(std::string_view edition);
std::vector<const Provider*> GameProviders(std::string_view edition);
update::Release ProviderRelease(const Provider& p,std::string_view json);
void InstallPackage(const fs::path& root,const Provider& p,const update::Release& release,const fs::path& package);

struct LocalPackage {const Provider* provider{};update::Release release;};
LocalPackage InspectPackage(const fs::path& package);
bool HasRollback(const fs::path& root,const Provider& p);
void RollbackPackage(const fs::path& root,const Provider& p);
struct ProviderState {
  bool installed{};
  std::string version,latest;
  int64_t checked{};
  std::string publishedAt{},error{};
  bool installFailed{};
  bool Newer() const;
};
struct ProviderUpdates {
  std::map<std::string,ProviderState> states;
  std::map<std::string,std::shared_future<ProviderState>> local;
  std::map<std::string,std::future<ProviderState>> checks;
  std::function<std::string(const std::string&)> fetchLatest;
  std::optional<update::Request> install;
  std::string installing;
  bool Installing(std::string_view edition) const;
  std::optional<update::Result> FinishInstall();
  void Check(const fs::path& root,bool online,bool startup=true);
  void Install(const fs::path& root,const Provider& p);
  void InstallLocal(const fs::path& root,const Provider& p,update::Release release,fs::path file);
  void RolledBack(const fs::path& root,const Provider& p);
  bool Poll();
  const ProviderState& State(const Provider& p) const;
  std::pair<bool,bool> Dots(std::string_view edition,const Provider* active) const;
};
}