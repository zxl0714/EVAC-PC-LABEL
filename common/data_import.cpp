#include "common/data_import.h"
#include "common/launch.h"
#include "common/settings.h"
#ifdef _WIN32
#include "common/windows_publish.h"
#else
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#endif
#include <random>
#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

namespace cave {
namespace {
struct Entry {fs::path relative;uint64_t bytes;std::string hash;};
bool SamePath(const fs::path& a,const fs::path& b) {return Within(a,b) && Within(b,a);}
void NoLinks(const fs::path& path,const fs::path& root) {
  if (!Within(path.lexically_normal(),root) || SamePath(path.lexically_normal(),root))
    throw std::runtime_error("Copy target must stay inside the collection");
  for (auto item=path;!SamePath(item,root);) {
#ifdef _WIN32
    const auto attributes=GetFileAttributesW(item.c_str());
    if (attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT))
      throw std::runtime_error("Copy paths must not contain file links or directory junctions");
    if (attributes==INVALID_FILE_ATTRIBUTES && GetLastError()!=ERROR_FILE_NOT_FOUND && GetLastError()!=ERROR_PATH_NOT_FOUND)
      throw std::runtime_error("Cannot inspect copy path");
#else
    if(fs::is_symlink(fs::symlink_status(item)))throw std::runtime_error("Copy paths must not contain symbolic links");
#endif
    const auto parent=item.parent_path();
    if(parent.empty() || parent==item)throw std::runtime_error("Copy path cannot reach its collection root");
    item=parent;
  }
}
bool RenameNew(const fs::path& source,const fs::path& target) {
#ifdef _WIN32
  return PublishNewDirectory(source,target,[]{})==ERROR_SUCCESS;
#else
  return renameat2(AT_FDCWD,source.c_str(),AT_FDCWD,target.c_str(),RENAME_NOREPLACE)==0;
#endif
}
constexpr auto kGuide=L"README.txt";
struct PreservedFile {
  uint64_t bytes{};std::string hash;
  bool operator==(const PreservedFile&) const=default;
};
struct PreservedTarget {
  std::map<fs::path,PreservedFile> files;
  std::set<fs::path> directories;
  bool operator==(const PreservedTarget&) const=default;
};
std::optional<PreservedTarget> AvailableTarget(const fs::path& target,const fs::path& root,std::string_view game) {
  if(!fs::exists(target))return {};
  const bool preserves_arrange=PreservesXArrangeOnImport(game);
  const auto fail=[preserves_arrange] {throw std::runtime_error(preserves_arrange?
      "The import destination must contain only the placement guide or X Arrange folder":
      "The collection data directory is not empty; only a placement guide may be preserved");};
  if(!fs::is_directory(target))fail();
  PreservedTarget preserved;
  for(const auto& item:fs::recursive_directory_iterator(target)) {
    NoLinks(item.path(),root);
    const auto relative=item.path().lexically_relative(target);
    const bool arrange=preserves_arrange && IsXArrangeName(*relative.begin());
    if(item.is_directory() && arrange) {
      preserved.directories.insert(relative);
      continue;
    }
    if(!item.is_regular_file())fail();
    const auto bytes=item.file_size();
    const bool guide=relative==kGuide && bytes<=1024*1024;
    if(!guide && !(arrange && relative.has_parent_path()))fail();
    preserved.files.emplace(relative,PreservedFile{bytes,Sha256(item.path())});
  }
  return preserved;
}
struct Stage {
  fs::path directory,container,root;
  bool owned{};
  ~Stage() {
    if (!owned) return;
    try {
      // Clean only the exact fresh staging directory owned by this transaction.
      // Refuse cleanup if any path was redirected after creation.
      NoLinks(directory,root);
      const auto actual=fs::canonical(directory);
      if (!SamePath(actual,directory) || !SamePath(actual.parent_path(),container) || !Within(actual,root)) return;
      for (const auto& item:fs::recursive_directory_iterator(actual)) NoLinks(item.path(),root);
      fs::remove_all(actual);
    } catch (...) {} // A retained .copy-* directory is never an installed game.
  }
};
fs::path ImportDestination(const fs::path& root,const Game& game,const fs::path& source) {
  NoLinks(root/FromUtf8(game.data_dir),root);
  const auto target=DataChild(root,game.data_dir),container=root/"game-data";
  if (!SamePath(target.parent_path(),container)) throw std::runtime_error("Copy target must be game-data/<game>");
  NoLinks(target,root);
  if (Within(target,source) || Within(source,target))
    throw std::runtime_error("Source and collection copy must not overlap");
  ValidateOutputs(Paths(root,game.id,source));
  ValidateOutputs(Paths(root,game.id,target));
  (void)AvailableTarget(target,root,game.id);
  return target;
}
Stage CreateStage(const fs::path& root,const fs::path& container,std::string_view id) {
  std::random_device random;
  std::uniform_int_distribution<unsigned> byte(0,255);
  std::string name=".copy-"+std::string(id)+"-";
  constexpr auto hex="0123456789abcdef";
  for(unsigned i=0;i<16;++i) {
    const auto value=byte(random);
    name.push_back(hex[value>>4]);name.push_back(hex[value&15]);
  }
  NoLinks(container,root);fs::create_directories(container);NoLinks(container,root);
  const auto directory=container/name;
#ifdef _WIN32
  if(!fs::create_directory(directory))throw std::runtime_error("Cannot create import staging folder");
#else
  if(::mkdir(directory.c_str(),0700)!=0)throw std::system_error(errno,std::generic_category(),"Cannot create import staging folder");
#endif
  return Stage{directory,container,root,true};
}
CopyResult Publish(const fs::path& root,const Game& game,const fs::path& source,const fs::path& target,
                   Stage& stage,const fs::path& staged_directory,const std::function<void()>& check,
                   uint64_t files,uint64_t total) {
  check();NoLinks(target,root);const auto existing=AvailableTarget(target,root,game.id);
  fs::path guide_backup;
  if(existing) {
    const auto staged=[&](const fs::path& relative) {
      const auto top=*relative.begin();
      if(!IsXArrangeName(top))return DataChild(staged_directory,Utf8(relative));
      return XArrangePath(staged_directory,relative==top?fs::path{}:relative.lexically_relative(top));
    };
    for(const auto& relative:existing->directories)fs::create_directories(staged(relative));
    for(const auto& [relative,entry]:existing->files) {
      check();
      const auto original=DataChild(target,Utf8(relative)),preserved=staged(relative);
      if(fs::exists(preserved)) {
        if(!fs::is_regular_file(preserved) || fs::file_size(preserved)!=entry.bytes || Sha256(preserved)!=entry.hash)
          throw std::runtime_error("Source and destination have different files at "+Utf8(relative)+"; existing files were preserved");
      } else if(!fs::copy_file(original,preserved,fs::copy_options::none))throw std::runtime_error("Cannot preserve "+Utf8(relative));
      fs::permissions(preserved,fs::perms::owner_write,fs::perm_options::add);
      if(fs::file_size(preserved)!=entry.bytes || Sha256(preserved)!=entry.hash)
        throw std::runtime_error("Destination file changed during copy; existing files were preserved");
    }
    check();
    if(AvailableTarget(target,root,game.id)!=existing)
      throw std::runtime_error("Destination changed during copy; existing files were preserved");
    // Retain the original destination as a recoverable cache backup. The
    // game-data target is still published with one non-overwriting rename.
    const auto parent=root/"cache"/FromUtf8(game.id)/"contract-1"/"import-guides";
    NoLinks(parent,root);
    if(Within(parent,source) || Within(source,parent))throw std::runtime_error("Guide backup overlaps read-only source data");
    fs::create_directories(parent);NoLinks(parent,root);guide_backup=parent/stage.directory.filename();NoLinks(guide_backup,root);
    if(!RenameNew(target,guide_backup))throw std::runtime_error("Cannot preserve the original destination files");
    try {
      if(AvailableTarget(guide_backup,root,game.id)!=existing)throw std::runtime_error("Destination changed during copy");
      if(!RenameNew(staged_directory,target))throw std::runtime_error("Cannot publish copied game data");
    } catch(const std::exception& error) {
      if(!RenameNew(guide_backup,target))
        throw std::runtime_error(std::string(error.what())+"; original destination retained at "+Utf8(guide_backup));
      throw;
    }
  } else {
    // A concurrent import may have published its directory since we checked.
    if (!RenameNew(staged_directory,target))
      throw std::runtime_error("Cannot publish copied game data; existing target was preserved");
  }
  if(staged_directory==stage.directory)stage.owned=false;
  try {SetDataDirectory(root,game,target);}
  catch(const std::exception& error) {
    throw std::runtime_error("Data copied and verified, but config.ini was not updated: "+std::string(error.what()));
  }
  return {target,files,total,guide_backup};
}

}
CopyResult CopyDataToCollection(const fs::path& requested_root,const Game& game,const fs::path& requested_source,
                                CopyProgress progress,std::function<bool()> cancelled) {
  const auto root=fs::canonical(requested_root),source=fs::canonical(requested_source);
  if (!game.integrated || game.coming_soon || game.files.empty())
    throw std::runtime_error("This game does not have a supported data layout yet");
  const bool disc_only=game.backend=="ps2";
  const bool single_disc=disc_only && fs::is_regular_file(source);
  const auto source_root=single_disc?source.parent_path():source;
  if (!single_disc && !fs::is_directory(source)) throw std::runtime_error("Select the original game-data directory");
  const auto target=ImportDestination(root,game,source),container=target.parent_path();
  GameSession session(root);
  auto check=[&] {if(cancelled && cancelled())throw std::runtime_error("Game-data copy cancelled");};
  check();
  const auto inspection=InspectData(game,root,source,CheckLevel::Full);
  if (inspection.data_state!=DataState::Verified) {
    auto reason=inspection.reason;
    if (!inspection.problems.empty())reason+=" / "+inspection.problems.front();
    throw std::runtime_error("Unsupported or incomplete source data: "+reason);
  }
  std::vector<Entry> entries;
  std::vector<fs::path> directories;
  uint64_t total{};
  fs::file_time_type disc_source_time{},disc_copy_time{};
  if(disc_only) {
    const auto& image=inspection.disc_image;
    if(image.empty() || !SamePath(single_disc?image:image.parent_path(),source))throw std::runtime_error("Missing verified game disc image");
    NoLinks(image,source_root);
    total=fs::file_size(image);
    disc_source_time=fs::last_write_time(image);
    const auto identity=std::find_if(game.files.begin(),game.files.end(),[](const auto& file){return file.path=="disc.iso" && !file.program;});
    if(identity==game.files.end())throw std::runtime_error("Missing verified disc identity");
    entries.push_back({image.filename(),total,inspection.layout=="chd"?Sha256(image):std::string(identity->sha256)});
  } else {
  for (const auto& item:fs::recursive_directory_iterator(source)) {
    check();NoLinks(item.path(),source);
    const auto relative=item.path().lexically_relative(source);
    (void)DataChild(source,Utf8(relative));
    if (item.is_directory()) {directories.push_back(relative);continue;}
    if (!item.is_regular_file()) throw std::runtime_error("Unsupported file type in source data");
    const auto bytes=item.file_size();
    if (bytes>std::numeric_limits<uint64_t>::max()-total)throw std::runtime_error("Copy size exceeds supported bounds");
    total+=bytes;entries.push_back({relative,bytes,Sha256(item.path())});
  }
  }
  if (entries.empty())throw std::runtime_error("The source data directory is empty");
  check();
  auto stage=CreateStage(root,container,game.id);
  if(fs::space(stage.directory).available<total)throw std::runtime_error("Not enough free space for this game-data copy");
  for (const auto& directory:directories)fs::create_directories(DataChild(stage.directory,Utf8(directory)));
  uint64_t copied{};
  if(progress)progress(0,total);
  for (const auto& entry:entries) {
    check();NoLinks(stage.directory,root);
    const auto input=single_disc?source:DataChild(source,Utf8(entry.relative)),output=DataChild(stage.directory,Utf8(entry.relative));
    NoLinks(input,source_root);NoLinks(output,root);
    fs::create_directories(output.parent_path());
    if (!fs::copy_file(input,output,fs::copy_options::none))throw std::runtime_error("Cannot copy a game-data file");
    // Only the fresh copy is made writable, so a cancelled transaction can be
    // removed even when the source medium marked its files read-only.
    fs::permissions(output,fs::perms::owner_write,fs::perm_options::add);
    if (fs::file_size(input)!=entry.bytes || fs::file_size(output)!=entry.bytes ||
        Sha256(output)!=entry.hash || (disc_only?fs::last_write_time(input)!=disc_source_time:Sha256(input)!=entry.hash))
      throw std::runtime_error("Game-data copy verification failed; source or output changed");
    if(disc_only)disc_copy_time=fs::last_write_time(output);
    copied+=entry.bytes;if(progress)progress(copied,total);
  }
  check();
  if (InspectData(game,root,stage.directory,disc_only?CheckLevel::Programs:CheckLevel::Full).data_state!=
      (disc_only?DataState::Unverified:DataState::Verified))
    throw std::runtime_error("Copied data no longer matches the supported version");
  // Compare exact inventories, not just counts. Re-read all bytes, including
  // extra resources, so a concurrent edit cannot publish a mixed snapshot.
  std::map<fs::path,const Entry*> expected_files;
  for(const auto& entry:entries)expected_files.emplace(entry.relative,&entry);
  const std::set<fs::path> expected_directories(directories.begin(),directories.end());
  for(const auto& directory:{source,stage.directory}) {
    if(disc_only && directory==source) {
      const auto current=InspectData(game,root,source,CheckLevel::Programs);
      if(current.disc_image!=inspection.disc_image || current.data_state!=DataState::Unverified ||
         fs::last_write_time(current.disc_image)!=disc_source_time)
        throw std::runtime_error("The source disc image changed during copy verification");
      continue;
    }
    size_t current_files{};std::set<fs::path> current_directories;
    for(const auto& item:fs::recursive_directory_iterator(directory)) {
      check();NoLinks(item.path(),directory);
      const auto relative=item.path().lexically_relative(directory);
      if(item.is_directory()) {current_directories.insert(relative);continue;}
      const auto found=expected_files.find(relative);
      if(!item.is_regular_file() || found==expected_files.end() || item.file_size()!=found->second->bytes ||
         (disc_only?fs::last_write_time(item.path())!=disc_copy_time:Sha256(item.path())!=found->second->hash))
        throw std::runtime_error("Game-data files changed during copy verification");
      ++current_files;
    }
    if(current_files!=entries.size() || current_directories!=expected_directories)
      throw std::runtime_error("Game-data layout changed during copy verification");
  }
  return Publish(root,game,source,target,stage,stage.directory,check,entries.size(),total);
}
CopyResult ExtractDataToCollection(const fs::path& requested_root,const Game& game,const fs::path& requested_file,
                                   const ExtractGameData& extract,std::function<bool()> cancelled) {
  const auto root=fs::canonical(requested_root),source=fs::canonical(requested_file);
  if(!game.integrated || game.coming_soon || game.files.empty() || !fs::is_regular_file(source))
    throw std::runtime_error("Select a supported game's data container");
  const auto target=ImportDestination(root,game,source);
  GameSession session(root);
  auto check=[&] {if(cancelled && cancelled())throw std::runtime_error("Game-data copy cancelled");};
  check();
  auto stage=CreateStage(root,target.parent_path(),game.id);
  const auto data=stage.directory/"data";
  extract(data);
  check();
  const auto inspection=InspectData(game,root,data,CheckLevel::Full);
  if(inspection.data_state!=DataState::Verified) {
    auto reason=inspection.reason;
    if(!inspection.problems.empty())reason+=" / "+inspection.problems.front();
    throw std::runtime_error("Unsupported or incomplete extracted data: "+reason);
  }
  uint64_t files{},bytes{};
  for(const auto& entry:fs::recursive_directory_iterator(data)) {
    check();NoLinks(entry.path(),stage.directory);
    if(entry.is_directory())continue;
    if(!entry.is_regular_file())throw std::runtime_error("Unsupported extracted file");
    ++files;bytes+=entry.file_size();
  }
  return Publish(root,game,source,target,stage,data,check,files,bytes);
}

}
