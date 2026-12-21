#pragma once
#include "common/ini.h"
#include "common/paths.h"
#include "launcher/provider_registry.h"

namespace cave::launcher {
inline std::string ProviderSection(const Provider& p) { return "provider."+p.id; }

// Only game files can come from another collection. Executables and player
// profiles always remain in the active installation.
inline fs::path ProviderDataOverride(const Provider& p,const fs::path& root,const Ini& ini) {
  if(p.adapter!=Adapter::Sdoj && !p.acceptsDataRoot)return {};
  if(auto path=ini.Get(ProviderSection(p),"data_dir");path && !path->text.empty())
    return Resolve(root,FromUtf8(path->text));
  return {};
}
inline fs::path OtherCollectionData(const Provider& p,const fs::path& root,const Ini& ini) {
  if(p.adapter!=Adapter::Sdoj && !p.acceptsDataRoot)return {};
  auto base=ini.Get("collection","game_data_root");
  if(!base || base->text.empty())return {};
  const auto folder=Resolve(root,FromUtf8(base->text));
  if(folder.filename()!="game-data" || folder.parent_path()==root)return {};
  const auto target=folder.parent_path()/p.directory/(p.adapter==Adapter::Sdoj?"game_data":p.data);
  const auto* edition=nativeRegistry.Find(p.edition);
  if(fs::is_regular_file(target/(edition?edition->marker:"default.xex")))return target;
  return {};
}
}
