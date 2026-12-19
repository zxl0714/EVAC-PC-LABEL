#include "provider_update.h"
#include "external_program.h"
#include "arcade_recomp.h"
#include "common/catalogue.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <random>
#include <thread>
#ifdef _WIN32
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
  for(const auto& p:BundledProviders()) {
#ifdef __linux__
    // Linux loads bundled native entries together with local registrations.
    if(p.adapter==Adapter::Native)continue;
#endif
    if(p.edition==edition)result.push_back(&p);
  }
#ifdef __linux__
  for(const auto& p:nativeRegistry.providers)if(p.edition==edition)result.push_back(&p);
#endif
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

void InstallPackage(const fs::path& root,const Provider& p,const update::Release& release,const fs::path& package) {
  Require(release.program && fs::file_size(package)==release.program->bytes &&
          Sha256(package)==release.program->sha256,"Provider package SHA-256 mismatch");
  auto files=Unpack(package);
  const auto exe=p.builds.at(kProviderTarget);
  std::optional<std::string> prefix;
  for(const auto& [path,bytes]:files) {
    if(path!=exe && !path.ends_with("/"+exe))continue;
    Require(!prefix && !bytes.empty(),"Ambiguous or empty executable");
    prefix=path.substr(0,path.size()-exe.size());
  }
  Require(prefix.has_value(),"Expected program missing from package");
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
  for(const auto& [path,bytes]:files) {
    if(!path.starts_with(*prefix))continue;
    const auto name=path.substr(prefix->size());
    const bool executable=name==exe || name=="tools/extract-xiso/extract-xiso" || name=="tools/extract-xiso/extract-xiso.exe";
    const bool top=name.find('/')==name.npos;
    // Never import ROMs, saves, per-user settings or arbitrary subdirectories.
    if(!executable && !(top && (name.ends_with(".dll") || name.ends_with(".so") || name=="gamecontrollerdb.txt" ||
         name=="CHANGES.txt" || name=="README.txt" || name=="README.md" || name.starts_with("LICENSE") ||
         name=="THIRD_PARTY_NOTICES.md" || (name.ends_with(".toml") && !fs::exists(dest/name)))) &&
         !(name.starts_with("licenses/") && name.ends_with(".txt")) && name!="tools/extract-xiso/LICENSE.TXT" &&
         name!="translation/english.tsv" && name!="translation/CHANGES.txt" && name!="translation/README.txt")continue;
    stage(name,bytes.data(),bytes.size(),executable);
  }
  const auto receipt=p.id+" "+release.tag+" "+std::to_string(files.at(*prefix+exe).size())+"\n";
  stage("evac-version.txt",receipt.data(),receipt.size());
  GameSession session(root);
  try {
    for(auto& c:changes) {
      fs::create_directories(c.target.parent_path());
      if(fs::exists(c.target)){fs::rename(c.target,c.backup);c.moved=true;}
      fs::rename(c.source,c.target);c.placed=true;
    }
  } catch(...) {
    for(auto it=changes.rbegin();it!=changes.rend();++it) {
      std::error_code ec;
      if(it->placed)fs::remove(it->target,ec);
      if(it->moved)fs::rename(it->backup,it->target,ec);
      if(ec)temp.keep=true;
    }
    throw;
  }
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
std::string CheckLatest(const fs::path& root,const Provider& p) {
  const auto base=root/"user-data";
  Require(!IsLinkedPath(base),"Linked update cache");
  const auto file=base/("provider-"+p.id+"-"+kProviderTarget+".cache");
  Require(!IsLinkedPath(file),"Linked provider cache");
  std::string repository,tag;
  update::State clock;
  if(std::ifstream(file)>>repository>>clock.checked>>clock.attempted>>tag &&
     repository==p.repository && VersionOf(tag)) {
    if(!Due(clock,Now()))return tag;
  } else {clock={};tag.clear();}
  clock.attempted=Now();
  try {
    tag=ProviderRelease(p,GithubLatest(p.repository)).tag;
    clock.checked=clock.attempted;
  } catch(const std::exception&) {
    if(tag.empty())return {};
  }
  try {
    Temp temp(base);
    auto staged=temp.path/"version";
    std::ofstream out(staged);
    out<<p.repository<<" "<<clock.checked<<" "<<clock.attempted<<" "<<tag<<"\n";
    out.close();
    if(out)fs::rename(staged,file);
  } catch(const std::exception&) {}
  return tag;
}
}
void ProviderUpdates::Check(const fs::path& root,bool online) {
  std::vector<std::packaged_task<ProviderState()>> tasks;
  for(const auto& game:LauncherCatalogue())for(auto* provider:GameProviders(game.id)) {
    if(checks.contains(provider->id) || installing==provider->id)continue;
    tasks.emplace_back([root,p=*provider,online] {
      ProviderState state;
      try {
        const auto dir=Destination(root,p);
        state.installed=fs::is_regular_file(dir/p.builds.at(kProviderTarget));
        if(state.installed) {
          state.version=InstalledTag(dir,p);
          if(online && !state.version.empty())state.latest=CheckLatest(root,p);
        }
      } catch(const std::exception&) {}
      return state;
    });
    checks.emplace(provider->id,tasks.back().get_future());
  }
  // One worker, no UI references. Closing the library never waits for GitHub.
  if(!tasks.empty())std::thread([work=std::move(tasks)]() mutable {
    for(auto& task:work)task();
  }).detach();
}
bool ProviderUpdates::Poll() {
  bool changed=false;
  for(auto it=checks.begin();it!=checks.end();) {
    if(it->second.wait_for(std::chrono::seconds(0))!=std::future_status::ready){++it;continue;}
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
    if(result->okay)states[installing]={true,result->release->tag,result->release->tag};
    installing.clear();
  }
  return result;
}
void ProviderUpdates::Install(const fs::path& root,const Provider& p) {
  Require(!install,"Another installation is in progress");
  checks.erase(p.id);
  install.emplace([root,p] {
    auto release=ProviderRelease(p,GithubLatest(p.repository));
    const auto dest=Destination(root,p);
    const auto local=VersionOf(InstalledTag(dest,p));
    Require(!local || *local<=*VersionOf(release.tag),"Refusing to downgrade provider");
    Temp temp(dest);
    auto path=temp.path/"package";
    DownloadProvider(*release.program,path);
    InstallPackage(root,p,release,path);
    return Result{true,release,{}};
  });
  installing=p.id;
}
}
