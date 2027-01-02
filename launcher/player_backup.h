#pragma once
#include "common/config_update.h"
#include "common/launch.h"
#include "common/settings.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <chrono>
#include <cstdlib>
#include <map>
#include "launcher/provider_registry.h"
#include <algorithm>
#include <set>

namespace cave::launcher::backup {
using Json=nlohmann::json;
inline void Check(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
inline fs::path Child(const fs::path& base,const fs::path& rel) {
  auto target=base;
  Check(!IsLinkedPath(base) && !rel.empty() && !rel.has_root_path(),"Invalid backup path");
  for(const auto& component:rel) {
    auto part=Utf8(component);
    Check(!part.empty() && part!="." && part!=".." && part.back()!='.' && part.back()!=' ' &&
          part.find_first_of(":\\/")==part.npos,"Invalid backup path");
    target/=component;
    Check(!IsLinkedPath(target),"Cannot back up or restore linked files");
  }
  return target;
}
inline fs::path Unique(const fs::path& base,std::string prefix) {
  fs::create_directories(base);
  const auto stamp=std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
  for(int i=0;i<100;++i) {
    auto dir=base/(prefix+std::to_string(stamp)+"-"+std::to_string(i));
    if(fs::create_directory(dir))return dir;
  }
  throw std::runtime_error("Cannot create a unique backup");
}
inline fs::path Folder(const fs::path& root) {return Child(root,"backups/players");}
inline void UpgradeConfig(const fs::path& root) {
  auto file=EnsureConfig(root);
  const auto before=Ini::ReadText(file);
  const auto ini=Ini::Parse(before),defaults=Ini::Parse(DefaultConfig());
  std::vector<IniEdit> additions;
  // Test builds wrote a launcher-only key that older game runtimes reject.
  if(ini.Get("display","portrait"))additions.push_back({"display","portrait",{},true});
  for(const auto& [key,value]:defaults.Values())
    if(!ini.Get(key.first,key.second))additions.push_back({key.first,key.second,value.text});
  if(additions.empty())return;
  // Validate the merged document before creating a backup or publishing it.
  const auto merged=Ini::Parse(EditIni(before,additions));
  for(const auto& [key,value]:ini.Values()) {
    if(key.first=="display" && key.second=="portrait")continue;
    const auto* kept=merged.Get(key.first,key.second);
    Check(kept && kept->text==value.text,"Upgrade would change an existing setting");
  }
  const auto copy=Unique(Child(root,"backups/config"),"before-")/"config.ini";
  fs::copy_file(file,copy);
  Check(Ini::ReadText(copy)==before,"Configuration changed during backup");
  UpdateIniFile(file,before,additions);
}
inline std::string Generic(const fs::path& path) {
  auto text=Utf8(path);
  std::replace(text.begin(),text.end(),'\\','/');
  return text;
}
// External programs never choose a restore destination in the archive.
using Locations=std::map<std::string,fs::path>;
inline Locations ExternalSaves(const fs::path& root) {
  Locations paths;
  for(const auto& p:BundledProviders()) {
    if(p.id=="eandis.sdoj" || p.id=="cerroverb.espgaluda2")
      paths.emplace(p.id,Child(root,FromUtf8(p.directory)/"user_data"));
#ifndef _WIN32
    if(p.id=="cerroverb.futari" && fs::is_directory(Child(root,FromUtf8(p.directory)))) {
      if(const char* home=std::getenv("HOME");home && *home && fs::path(home).is_absolute())
        paths.emplace(p.id,Child(fs::path(home),".local/share/futari"));
    }
#endif
  }
  return paths;
}
// Only known settings filenames beside the executables may be restored.
inline Locations ExternalSettings(const fs::path& root) {
  Locations result;
  for(const auto& p:BundledProviders()) {
    auto add=[&](const std::string& file) {
      result.emplace(p.id+"/"+file,Child(root,FromUtf8(p.directory)/file));
    };
    if(p.id=="eandis.sdoj")add("saidaioujou_recomp_tu1.toml");
    if(p.id=="cerroverb.futari")add("futari.toml");
    if(p.id=="cerroverb.espgaluda2")add("espgaluda2.toml");
  }
  return result;
}
inline fs::path Destination(const fs::path& data,const Locations& locations,const Locations& settings,const fs::path& rel) {
  auto path=Child(data,rel);
  if(*rel.begin()=="external-settings") {
    const auto item=settings.find(Generic(rel.lexically_relative("external-settings")));
    Check(item!=settings.end(),"Unsupported external settings file");
    return item->second;
  }
  if(*rel.begin()!="external-saves")return path;
  auto it=rel.begin();
  ++it;
  Check(it!=rel.end(),"Missing external save ID");
  auto id=Utf8(*it);
  auto found=locations.find(id);
  if(found==locations.end())throw std::runtime_error("Install the matching external project before restoring: "+id);
  return Child(found->second,rel.lexically_relative(fs::path("external-saves")/FromUtf8(id)));
}
inline bool Allowed(const fs::path& rel) {
  if(rel=="config.ini" || rel=="details.ini" || rel=="windows.ini")return true;
  if(!rel.has_parent_path() || rel.filename()==".profile.lock")return false;
  auto first=Utf8(*rel.begin());
  if(first=="provider-saves" || first=="external-saves" || first=="external-settings")return true;
  for(const auto& p:BundledProviders())if(p.adapter==Adapter::Arcade && first==p.edition)return true;
  if(first=="replays")return rel.extension()==".replay" || rel.extension()==".json";
  for(auto& g:Catalogue())if(first==g.id)return true;
  return false;
}
inline fs::path Snapshot(const fs::path& root) {
  const auto data=Child(root,"user-data"),dir=Unique(Folder(root),"evac-");
  auto list=Json::array();
  auto save=[&](const fs::path& file,fs::path rel={}) {
    if(rel.empty())rel=file.lexically_relative(data);
    if(!Allowed(rel))return;
    auto dest=Child(dir,rel);
    fs::create_directories(dest.parent_path());
    fs::copy_file(file,dest);
    list.push_back({{"path",Generic(rel)},{"sha256",Sha256(dest)}});
  };
  save(Child(data,"config.ini"));
  for(auto name:{"details.ini","windows.ini"})if(fs::exists(data/name))save(Child(data,name));
  auto tree=[&](const fs::path& folder,const fs::path& prefix=fs::path{}){
    if(!fs::exists(folder))return;
    for(auto& item:fs::recursive_directory_iterator(folder)) {
      Check(!IsLinkedPath(item.path()),"Linked save file");
      if(item.is_regular_file()) {
        auto rel=prefix.empty()?item.path().lexically_relative(data):prefix/item.path().lexically_relative(folder);
        save(Child(folder,item.path().lexically_relative(folder)),rel);
      }
    }
  };
  for(auto& game:Catalogue())tree(Child(data,FromUtf8(game.id)));
  for(const auto& p:BundledProviders())if(p.adapter==Adapter::Arcade)tree(Child(data,FromUtf8(p.edition)));
  tree(Child(data,"provider-saves"));
  for(const auto& [id,path]:ExternalSaves(root))
    tree(path,fs::path("external-saves")/FromUtf8(id));
  for(const auto& [key,path]:ExternalSettings(root))if(fs::is_regular_file(path))
    save(path,fs::path("external-settings")/FromUtf8(key));
  tree(Child(data,"replays"));
  std::ofstream out(dir/"manifest.tmp",std::ios::binary);
  auto text=Json{{"version",1},{"files",list}}.dump(2);
  Check(text.size()<=16*1024*1024,"Backup manifest too large");
  out<<text;
  out.close();
  Check(bool(out),"Cannot publish backup manifest");
  fs::rename(dir/"manifest.tmp",dir/"evac-backup.json");
  return dir;
}
inline fs::path Create(const fs::path& root) {
  GameSession lock(root);
  return Snapshot(root);
}
inline fs::path Restore(const fs::path& root,const fs::path& source) {
  GameSession lock(root);
  const auto manifest=Child(source,"evac-backup.json"),data=Child(root,"user-data");
  Check(fs::file_size(manifest)<=16*1024*1024,"Backup manifest too large");
  auto doc=Json::parse(std::ifstream(manifest));
  Check(doc.at("version")==1 && doc.at("files").is_array(),"Unsupported backup");
  const auto locations=ExternalSaves(root),settings=ExternalSettings(root);
  struct Entry {fs::path rel,target,scratch;bool moved{},placed{};};
  std::vector<Entry> plan;
  std::set<fs::path> paths;
  auto staging=Unique(Child(root,"backups/staging"),"restore-");
  bool keep=false;
  try {
    for(auto& record:doc.at("files")) {
      auto rel=FromUtf8(record.at("path").get<std::string>());
      auto src=Child(source,rel),target=Destination(data,locations,settings,rel),copy=Child(staging/"new",rel);
      Check(Allowed(rel) && paths.insert(rel).second && fs::is_regular_file(src) &&
            (!fs::exists(target)||fs::is_regular_file(target)),"Invalid backup entry");
      fs::create_directories(copy.parent_path());
      fs::copy_file(src,copy);
      Check(Sha256(copy)==record.at("sha256").get<std::string>(),"Backup checksum mismatch");
      plan.push_back({rel,target,{}});
    }
    Check(paths.contains("config.ini"),"Missing config.ini");
    (void)ResolveSharedSettings(Ini::Load(staging/"new/config.ini"));
    const auto previous=Snapshot(root);
    for(auto& e:plan) {
      const auto& target=e.target;
      // External saves may live on a different volume. Publish by renaming
      // sibling files, retaining the old file until every entry succeeds.
      const bool external=*e.rel.begin()=="external-saves" || *e.rel.begin()=="external-settings";
      auto prepared=staging/"new"/e.rel;
      auto old=staging/"old"/e.rel;
      fs::create_directories(target.parent_path());
      if(external) {
        e.scratch=Unique(target.parent_path(),".evac-restore-");
        old=e.scratch/"old";
        fs::copy_file(prepared,e.scratch/"new");
        prepared=e.scratch/"new";
      }
      if(fs::exists(target)) {
        fs::create_directories(old.parent_path());
        fs::rename(target,old);e.moved=true;
      }
      fs::rename(prepared,target);e.placed=true;
    }
    std::error_code ec;
    for(auto& e:plan)if(!e.scratch.empty())fs::remove_all(e.scratch,ec);
    fs::remove_all(staging,ec);
    return previous;
  }catch(...) {
    for(auto i=plan.rbegin();i!=plan.rend();++i) {
      std::error_code ec;
      if(i->placed)fs::remove(i->target,ec);
      if(i->moved && !ec)fs::rename(i->scratch.empty()?staging/"old"/i->rel:i->scratch/"old",i->target,ec);
      if(!ec && !i->scratch.empty())fs::remove_all(i->scratch,ec);
      keep|=bool(ec);
    }
    std::error_code ec;
    if(!keep)fs::remove_all(staging,ec);
    throw;
  }
}
}
