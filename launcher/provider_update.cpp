#include "provider_update.h"
#include "external_program.h"
#include "arcade_recomp.h"
#include "common/catalogue.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <random>
#include <regex>
#include <thread>
#ifdef _WIN32
#include "common/windows_publish.h"
#include <miniz.h>
#else
#include <archive.h>
#include <archive_entry.h>
#endif

namespace cave::launcher {
namespace update {
std::string GithubLatest(const std::string& repository);
void DownloadProvider(const ProgramAsset& asset,const fs::path& path);
}
std::vector<const Provider*> RegisteredProviders(std::string_view edition) {
  std::vector<const Provider*> result;
  for(const auto& p:ActiveBundled()) {
    if(p.adapter==Adapter::Native && !nativeRegistry.providers.empty())continue;
    if(p.edition==edition)result.push_back(&p);
  }
  for(const auto& p:nativeRegistry.providers)if(p.edition==edition)result.push_back(&p);
  return result;
}

std::vector<const Provider*> GameProviders(std::string_view edition) {
  auto result=RegisteredProviders(edition);
  std::erase_if(result,[](const Provider* p){return !p->builds.contains(kProviderTarget);});
  return result;
}

namespace {
using namespace update;
void Require(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
auto VersionOf(std::string_view tag) {
  if(tag.ends_with("-linux"))tag.remove_suffix(6);
  return ParseVersion(tag);
}
bool Matches(const std::string& name) {
#ifdef _WIN32
  return name.ends_with("-win64.zip") || name.ends_with(".win-amd64.zip") || name.ends_with("-windows-x64.zip");
#elif defined(__aarch64__)
  return name.ends_with("linux-arm64.tar.gz") || name.ends_with("linux-aarch64.tar.gz");
#else
  return name.ends_with("linux-x64.tar.gz") || name.ends_with("linux-amd64.tar.gz") || name.ends_with("linux-x86_64.tar.gz");
#endif
}
fs::path Destination(const fs::path& root,const Provider& p) {
  const auto base=root/p.directory;
  Require(DataChild(root,p.directory)==base && !IsLinkedPath(base),"Redirected provider folder");
  const auto path=ExternalProgram(root,p.Program(kProviderTarget));
  Require(Within(path,base) && path.filename()==p.builds.at(kProviderTarget),"Unexpected provider path");
  return path.parent_path();
}
struct Temp {
  fs::path path;
  explicit Temp(const fs::path& base):path(base/(".evac-stage-"+std::to_string(std::random_device{}()))) {
    fs::create_directories(base);
    Require(fs::create_directory(path),"Cannot create provider staging directory");
  }
  bool keep{};
  ~Temp(){if(keep)return;std::error_code ec;fs::remove_all(path,ec);}
};

// Extract regular files into memory only. Never let an archive write paths, links or permissions.
using Files=std::map<std::string,std::vector<char>>;
Files Unpack(const fs::path& package) {
  Files files;
  uint64_t remaining=512ull<<20;
  auto allocate=[&](std::string name,uint64_t size)->std::vector<char>& {
    std::replace(name.begin(),name.end(),'\\','/');
    Require(!name.empty() && name.size()<240 && name.front()!='/' && files.size()<1024 &&
            size<=remaining && !files.contains(name),"Invalid provider archive");
    for(const auto& piece:fs::path(name)) {
      const auto part=piece.string();
      Require(!part.empty() && part.front()!='.' && part.back()!='.' && part.back()!=' ' &&
              part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_ .+()")==part.npos,
              "Invalid provider file name");
    }
    Require(name.find_first_of("\\:")==name.npos,"Unsafe provider path");
    remaining-=size;
    auto& bytes=files[name];bytes.resize(size);return bytes;
  };
#ifdef _WIN32
  std::ifstream input(package,std::ios::binary);
  std::vector<char> raw(fs::file_size(package));
  Require(bool(input.read(raw.data(),raw.size())),"Cannot read provider package");
  mz_zip_archive zip{};
  Require(mz_zip_reader_init_mem(&zip,raw.data(),raw.size(),0)!=0,"Invalid provider ZIP");
  struct End {mz_zip_archive& z;~End(){mz_zip_reader_end(&z);}} end{zip};
  for(mz_uint i=0;i<mz_zip_reader_get_num_files(&zip);++i) {
    mz_zip_archive_file_stat entry{};
    Require(mz_zip_reader_file_stat(&zip,i,&entry)!=0,"Invalid ZIP entry");
    if(entry.m_is_directory)continue;
    auto& bytes=allocate(entry.m_filename,entry.m_uncomp_size);
    Require(mz_zip_reader_extract_to_mem(&zip,i,bytes.data(),bytes.size(),0)!=0,"Cannot extract ZIP entry");
  }
#else
  std::unique_ptr<archive,decltype(&archive_read_free)> input(archive_read_new(),archive_read_free);
  auto* a=input.get();
  Require(a && archive_read_support_filter_gzip(a)==ARCHIVE_OK && archive_read_support_format_tar(a)==ARCHIVE_OK &&
          archive_read_open_filename(a,package.c_str(),65536)==ARCHIVE_OK,"Invalid provider tarball");
  archive_entry* entry{};
  int status;
  while((status=archive_read_next_header(a,&entry))==ARCHIVE_OK) {
    if(archive_entry_filetype(entry)==AE_IFDIR)continue;
    Require(archive_entry_filetype(entry)==AE_IFREG && !archive_entry_hardlink(entry) &&
            archive_entry_pathname(entry),"Unsupported archive entry");
    auto& bytes=allocate(archive_entry_pathname(entry),archive_entry_size(entry));
    Require(archive_read_data(a,bytes.data(),bytes.size())==la_ssize_t(bytes.size()),"Incomplete archive entry");
  }
  Require(status==ARCHIVE_EOF,"Incomplete provider archive");
#endif
  return files;
}
}

update::Release ProviderRelease(const Provider& p,std::string_view json) {
  const auto doc=nlohmann::json::parse(json);
  update::Release release;
  release.tag=doc.at("tag_name").get<std::string>();
  if(auto it=doc.find("published_at");it!=doc.end() && it->is_string()) {
    auto date=it->get<std::string>();
    if(date.size()==20 && date.find_first_not_of("0123456789-T:Z")==date.npos)
      release.publishedAt=std::move(date);
  }
  Require(!doc.value("draft",false) && !doc.value("prerelease",false) && VersionOf(release.tag).has_value(),"Invalid release");
  for(const auto& item:doc.at("assets")) {
    const auto name=item.at("name").get<std::string>();
    if(!Matches(name))continue;
    Require(!release.program && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")==name.npos,
            "Ambiguous release package");
    const auto url="https://github.com/"+p.repository+"/releases/download/"+release.tag+"/"+name;
    const auto digest=item.at("digest").get<std::string>();
    const auto size=item.at("size").get<uint64_t>();
    Require(item.at("browser_download_url")==url && digest.starts_with("sha256:") && ValidSha256(digest.substr(7)) &&
            size && size<=128ull<<20,"Invalid provider download details");
    release.program=ProgramAsset{url,digest.substr(7),size};
  }
  Require(release.program.has_value(),"No compatible package for this platform");
  return release;
}

LocalPackage InspectPackage(const fs::path& package) {
  Require(fs::is_regular_file(package) && fs::file_size(package)<=128ull<<20,"Expected a release archive up to 128 MiB");
  LocalPackage found;
  found.release.program=update::ProgramAsset{"",Sha256(package),fs::file_size(package)};
  auto files=Unpack(package);
  for(const auto& game:LauncherCatalogue())for(auto* p:GameProviders(game.id)) {
    const auto& exe=p->builds.at(kProviderTarget);
    for(auto& [path,bytes]:files)if(!bytes.empty() && (path==exe || path.ends_with("/"+exe))) {
      Require(!found.provider,"More than one matching program in this archive");
      found.provider=p;
    }
  }
  Require(found.provider,"No registered executable for this platform");
  std::smatch m;
  const auto name=Utf8(package.filename());
  if(std::regex_search(name,m,std::regex(R"((?:^|[^0-9.])([0-9]+\.[0-9]+\.[0-9]+(?:\.[0-9]+)?)(?:[^0-9]|$))")))
    found.release.tag="v"+m[1].str();
  return found;
}

namespace {
bool ProgramFile(const std::string& name,const std::string& exe) {
  const bool top=name.find('/')==name.npos;
  return name==exe || name=="tools/extract-xiso/extract-xiso" || name=="tools/extract-xiso/extract-xiso.exe" ||
    (top && (name.ends_with(".dll") || name.ends_with(".so") || name=="gamecontrollerdb.txt" ||
    name=="CHANGES.txt" || name=="README.txt" || name=="README.md" || name.starts_with("LICENSE") ||
    name=="THIRD_PARTY_NOTICES.md" || name=="evac-version.txt")) ||
    (name.starts_with("licenses/") && name.ends_with(".txt")) || name=="tools/extract-xiso/LICENSE.TXT" ||
    name=="translation/english.tsv" || name=="translation/CHANGES.txt" || name=="translation/README.txt";
}
// Windows readers can briefly hold a program or its backup directory open.
// Use the same bounded retry when undoing a partially completed update.
void MoveProgramPath(const fs::path& from,const fs::path& to,std::error_code& ec) {
#ifdef _WIN32
  ec.assign(static_cast<int>(PublishWindowsPath(from,to,false,[]{})),std::system_category());
#else
  fs::rename(from,to,ec);
#endif
}
void MoveProgramPath(const fs::path& from,const fs::path& to) {
  std::error_code ec;
  MoveProgramPath(from,to,ec);
  if(ec)throw fs::filesystem_error("Cannot move program path",from,to,ec);
}
void ReplaceFiles(const fs::path& root,const Provider& p,Files files,std::set<std::string> remove={}) {
  const auto exe=p.builds.at(kProviderTarget);
  const auto dest=Destination(root,p);
  Temp temp(dest);
  struct Change {fs::path target,source,backup;bool moved{},placed{};};
  std::vector<Change> changes;
  auto stage=[&](const std::string& name,const char* bytes,size_t size,bool executable=false) {
    const auto path=dest/name;
    Require(DataChild(dest,name)==path && !IsLinkedPath(path) && (!fs::exists(path) || fs::is_regular_file(path)),
            "Unsafe provider installation path");
    auto slot=temp.path/std::to_string(changes.size());
    changes.push_back({path,slot,temp.path/(std::to_string(changes.size())+".bak")});
    std::ofstream out(slot,std::ios::binary);
    out.write(bytes,size);out.close();
    Require(bool(out),"Cannot stage provider file");
#ifndef _WIN32
    if(executable)fs::permissions(slot,fs::perms::owner_exec,fs::perm_options::add);
#endif
  };
  GameSession session(root);
  const auto previous=dest/".evac-previous",next=temp.path/"next",prior=temp.path/"prior";
  Require(!IsLinkedPath(previous),"Linked rollback directory");
  const bool updating=fs::is_regular_file(dest/exe);
  auto manifest=nlohmann::json::object();
  auto remember=[&](const std::string& name) {
    if(!updating || !ProgramFile(name,exe))return;
    auto file=dest/name;
    if(!fs::exists(file)){manifest[name]=nullptr;return;}
    fs::create_directories((next/name).parent_path());
    fs::copy_file(file,next/name);
    manifest[name]=Sha256(next/name);
  };
  for(auto& [name,bytes]:files) {
    if(!ProgramFile(name,exe) && !(name.find('/')==name.npos && name.ends_with(".toml") && !fs::exists(dest/name)))continue;
    stage(name,bytes.data(),bytes.size(),name==exe || name.starts_with("tools/extract-xiso/extract-xiso"));
    remember(name);
  }
  for(auto& name:remove) {
    stage(name,"",0);
    changes.back().source.clear();
    remember(name);
  }
  if(updating) {
    std::ofstream out(next/"index.json");
    out<<nlohmann::json{{"provider",p.id},{"files",manifest}}.dump();
    out.close();
    Require(bool(out),"Cannot write program backup");
  }
  bool saved=false;
  try {
    for(auto& c:changes) {
      fs::create_directories(c.target.parent_path());
      if(fs::exists(c.target)){MoveProgramPath(c.target,c.backup);c.moved=true;}
      if(!c.source.empty()){MoveProgramPath(c.source,c.target);c.placed=true;}
    }
    if(updating) {
      if(fs::exists(previous)){
        const auto index=previous/"index.json";
        Require(fs::is_regular_file(index) && !IsLinkedPath(index) && fs::file_size(index)<=256*1024 &&
                nlohmann::json::parse(std::ifstream(index)).at("provider")==p.id,"Unrecognized backup directory");
        MoveProgramPath(previous,prior);saved=true;
      }
      MoveProgramPath(next,previous);
    }
  } catch(...) {
    if(saved) {
      std::error_code ec;
      MoveProgramPath(prior,previous,ec);
      temp.keep=bool(ec);
    }
    for(auto it=changes.rbegin();it!=changes.rend();++it) {
      std::error_code ec;
      if(it->placed)MoveProgramPath(it->target,it->source,ec);
      if(it->moved && !ec)MoveProgramPath(it->backup,it->target,ec);
      if(ec)temp.keep=true;
    }
    if(temp.keep)throw std::runtime_error("Automatic rollback incomplete. Recovery files: "+Utf8(temp.path));
    throw;
  }
}

}
void InstallPackage(const fs::path& root,const Provider& p,const update::Release& release,const fs::path& package) {
  Require(release.program && VersionOf(release.tag) && fs::file_size(package)==release.program->bytes &&
          release.program->bytes<=128ull<<20 && Sha256(package)==release.program->sha256,"Provider package SHA-256 mismatch");
  auto files=Unpack(package);
  const auto exe=p.builds.at(kProviderTarget);
  std::optional<std::string> prefix;
  for(const auto& [path,bytes]:files) {
    if(path!=exe && !path.ends_with("/"+exe))continue;
    Require(!prefix && !bytes.empty(),"Ambiguous or empty executable");
    prefix=path.substr(0,path.size()-exe.size());
  }
  Require(prefix.has_value(),"Expected program missing from package");
  const auto receipt=p.id+" "+release.tag+" "+std::to_string(files.at(*prefix+exe).size())+"\n";
  Files ready;
  for(auto& [path,bytes]:files)if(path.starts_with(*prefix))ready.emplace(path.substr(prefix->size()),std::move(bytes));
  ready["evac-version.txt"]=std::vector<char>(receipt.begin(),receipt.end());
  ReplaceFiles(root,p,std::move(ready));
}
bool HasRollback(const fs::path& root,const Provider& p) {
  try {return fs::is_regular_file(Destination(root,p)/".evac-previous/index.json");}
  catch(...){return false;}
}
void RollbackPackage(const fs::path& root,const Provider& p) {
  const auto dir=Destination(root,p)/".evac-previous";
  Require(!IsLinkedPath(dir) && !IsLinkedPath(dir/"index.json") && fs::file_size(dir/"index.json")<=256*1024,
          "Invalid program backup");
  auto doc=nlohmann::json::parse(std::ifstream(dir/"index.json"));
  const auto exe=p.builds.at(kProviderTarget);
  Require(doc.at("provider")==p.id && doc.at("files").is_object() && doc.at("files").contains(exe),"Incorrect program backup");
  Files files;
  std::set<std::string> remove;
  uint64_t total=0;
  for(auto& [name,hash]:doc.at("files").items()) {
    Require(ProgramFile(name,exe) && name.find("..")==name.npos && name.find_first_of("\\:")==name.npos &&
            DataChild(dir,name)==dir/name && !IsLinkedPath(dir/name),"Invalid program backup path");
    if(hash.is_null()){remove.insert(name);continue;}
    const auto size=fs::file_size(dir/name);
    Require(size<=512ull*1024*1024-total && Sha256(dir/name)==hash.get<std::string>(),"Program backup damaged");
    total+=size;
    auto& bytes=files[name];
    bytes.resize(size);
    std::ifstream input(dir/name,std::ios::binary);
    Require(bool(input.read(bytes.data(),size)),"Cannot read program backup");
  }
  Require(files.contains(exe) && !files.at(exe).empty(),"Missing backup program");
  ReplaceFiles(root,p,std::move(files),std::move(remove));
}

bool ProviderState::Newer() const {
  const auto local=VersionOf(version),remote=VersionOf(latest);
  return installed && local && remote && *remote>*local;
}
const ProviderState& ProviderUpdates::State(const Provider& p) const {
  static const ProviderState missing;
  auto it=states.find(p.id);
  return it==states.end()?missing:it->second;
}
std::pair<bool,bool> ProviderUpdates::Dots(std::string_view edition,const Provider* active) const {
  bool current=false,other=false;
  for(auto* p:GameProviders(edition))if(State(*p).Newer()) {
    if(active && active->id==p->id)current=true;
    else other=true;
  }
  return {current,other};
}

namespace {
std::string InstalledTag(const fs::path& dir,const Provider& p) {
  std::string id,tag;
  uint64_t bytes{};
  if(fs::is_regular_file(dir/p.builds.at(kProviderTarget)) && std::ifstream(dir/"evac-version.txt")>>id>>tag>>bytes && id==p.id && VersionOf(tag) &&
     bytes==fs::file_size(dir/p.builds.at(kProviderTarget)))return tag;
  if(p.adapter==Adapter::Sdoj && fs::is_regular_file(dir/"README.md") && fs::file_size(dir/"README.md")<256*1024) {
    // Some manually extracted Windows builds document the release tag here.
    constexpr std::string_view marker="`SDOJ_RELEASE_VERSION` (currently `";
    std::ifstream readme(dir/"README.md");
    for(std::string line;std::getline(readme,line);)if(line.starts_with(marker)) {
      const auto v=line.substr(marker.size(),line.find('`',marker.size())-marker.size());
      if(VersionOf(v))return v;
    }
  }
  if(p.adapter==Adapter::Arcade) {
    std::ifstream changes(dir/"CHANGES.txt");
    std::string line;
    for(int i=0;i<32 && std::getline(changes,line);++i)if(line.starts_with("## v")) {
      const auto v=line.substr(3,line.find(' ',3)-3);
      if(VersionOf(v))return v;
    }
  }
  return {};
}
fs::path CacheFile(const fs::path& root,const Provider& p) {
  const auto base=root/"user-data";
  Require(!IsLinkedPath(base),"Linked update cache");
  const auto file=base/("provider-"+p.id+"-"+kProviderTarget+".cache");
  Require(!IsLinkedPath(file),"Linked provider cache");
  return file;
}
void SaveLatest(const fs::path& root,const Provider& p,const Release& release,int64_t checked) {
  try {
    const auto file=CacheFile(root,p);
    Temp temp(file.parent_path());
    auto staged=temp.path/"version";
    std::ofstream out(staged);
    // Keep the original four fields readable by older launchers.
    out<<p.repository<<" "<<checked<<" "<<checked<<" "<<release.tag<<" "<<release.publishedAt<<"\n";
    out.close();
    if(out)fs::rename(staged,file);
  } catch(const std::exception&) {} // A read-only cache must not prevent an update.
}
ProviderState LocalState(const fs::path& root,const Provider& p) {
  ProviderState state;
  try {
    const auto dir=Destination(root,p);
    state.installed=fs::is_regular_file(dir/p.builds.at(kProviderTarget));
    if(state.installed)state.version=InstalledTag(dir,p);
    std::ifstream cache(CacheFile(root,p));
    std::string repository,tag;
    int64_t checked{},attempted{};
    if(cache>>repository>>checked>>attempted>>tag && repository==p.repository && VersionOf(tag)) {
      state.checked=checked;
      state.latest=tag;
      cache>>state.publishedAt;
    }
  } catch(const std::exception& e){state.error=e.what();}
  return state;
}
}
void ProviderUpdates::Check(const fs::path& root,bool online,bool startup) {
  using Task=std::packaged_task<ProviderState()>;
  std::vector<Task> reads,requests;
  for(const auto& game:LauncherCatalogue())for(auto* provider:GameProviders(game.id)) {
    if(checks.contains(provider->id) || installing==provider->id)continue;
    reads.emplace_back([root,p=*provider]{return LocalState(root,p);});
    auto pending=reads.back().get_future().share();
    local.emplace(provider->id,pending);
    requests.emplace_back([root,p=*provider,pending,online,startup,fetch=fetchLatest] {
      auto state=pending.get();
      if(!online || !state.installed || !state.error.empty())return state;
      if(!startup && !Due({state.checked,state.checked,{},{}},Now()))return state;
      try {
        const auto release=ProviderRelease(p,fetch?fetch(p.repository):GithubLatest(p.repository));
        state.latest=release.tag;
        state.publishedAt=release.publishedAt;
        state.checked=Now();
        SaveLatest(root,p,release,state.checked);
      } catch(const std::exception& e){state.error=e.what();}
      return state;
    });
    checks.emplace(provider->id,requests.back().get_future());
  }
  // Publish every local install before waiting on any network request.
  if(!reads.empty())std::thread([reads=std::move(reads),requests=std::move(requests)]() mutable {
    for(auto& read:reads)read();
    for(auto& request:requests)request();
  }).detach();
}
bool ProviderUpdates::Poll() {
  bool changed=false;
  for(auto it=local.begin();it!=local.end();) {
    if(it->second.wait_for(std::chrono::seconds(0))!=std::future_status::ready){++it;continue;}
    states[it->first]=it->second.get();
    changed=true;
    it=local.erase(it);
  }
  for(auto it=checks.begin();it!=checks.end();) {
    if(it->second.wait_for(std::chrono::seconds(0))!=std::future_status::ready){++it;continue;}
    local.erase(it->first);
    states[it->first]=it->second.get();
    changed=true;
    it=checks.erase(it);
  }
  return changed;
}
bool ProviderUpdates::Installing(std::string_view edition) const {
  if(install)for(auto* p:GameProviders(edition))if(p->id==installing)return true;
  return false;
}
std::optional<update::Result> ProviderUpdates::FinishInstall() {
  if(!install)return {};
  auto result=install->Poll();
  if(result) {
    install.reset();
    auto& state=states[installing];
    if(result->okay) {
      const auto& release=*result->release;
      if(release.program && release.program->url.empty()) {
        state.installed=true;state.version=release.tag;state.installFailed=false;state.error.clear();
      } else state={true,release.tag,release.tag,Now(),release.publishedAt};
    } else {
      state.error=result->error;
      state.installFailed=true;
    }
    installing.clear();
  }
  return result;
}
void ProviderUpdates::RolledBack(const fs::path& root,const Provider& p) {
  local.erase(p.id);checks.erase(p.id);
  states[p.id]=LocalState(root,p);
}
void ProviderUpdates::InstallLocal(const fs::path& root,const Provider& p,update::Release release,fs::path file) {
  Require(!install && VersionOf(release.tag),"Invalid release version");
  local.erase(p.id);checks.erase(p.id);
  states[p.id].error.clear();
  install.emplace([root,p,release,file] {
    InstallPackage(root,p,release,file);
    return update::Result{true,release,{}};
  });
  installing=p.id;
}
void ProviderUpdates::Install(const fs::path& root,const Provider& p) {
  Require(!install,"Another installation is in progress");
  local.erase(p.id);
  checks.erase(p.id);
  states[p.id].error.clear();
  install.emplace([root,p,fetch=fetchLatest] {
    auto release=ProviderRelease(p,fetch?fetch(p.repository):GithubLatest(p.repository));
    const auto dest=Destination(root,p);
    const auto local=VersionOf(InstalledTag(dest,p));
    Require(!local || *local<=*VersionOf(release.tag),"Refusing to downgrade provider");
    Temp temp(dest);
    auto path=temp.path/"package";
    DownloadProvider(*release.program,path);
    InstallPackage(root,p,release,path);
    SaveLatest(root,p,release,Now());
    return Result{true,release,{}};
  });
  installing=p.id;
}
}
