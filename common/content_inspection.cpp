#include "common/catalogue.h"
#include "common/paths.h"
#include "common/stfs.h"
#include "common/verification_cache.h"
#include <array>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include <Windows.h>
#endif

namespace cave {
fs::path ContentRelativePath(const ContentPackage& package, const DataFile& file) {
  const auto prefix=std::string(package.directory)+"/";
  if (!file.path.starts_with(prefix)) throw std::runtime_error("Content manifest file is outside its package");
  return FromUtf8(file.path.substr(prefix.size()));
}
std::vector<ContentInspection> InspectContent(const Game& game, const fs::path& requested, CheckLevel level,VerificationCache* cache) {
  std::vector<ContentInspection> results;
  for (const auto& package : game.content) {
    ContentInspection result;
    result.id = package.id; result.name = package.name;
    try {
      if (requested.empty() || !fs::exists(requested)) { results.push_back(std::move(result)); continue; }
      const auto source = fs::canonical(requested);
      if (!fs::is_directory(source)) throw std::runtime_error("DLC source must be a directory");
      auto less = [](const fs::path& a, const fs::path& b) {
#ifdef _WIN32
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
#else
        return a < b;
#endif
      };
      const auto unlinked=[&](const fs::path& path) {
        for(auto current=path;current!=source;current=current.parent_path()) {
          if(current.empty() || !Within(current,source))throw std::runtime_error("DLC path escapes source");
          if(IsLinkedPath(current))
            throw std::runtime_error("Linked DLC file or directory");
        }
      };
      const auto canonical=FromUtf8(package.directory);
      std::vector<fs::path> candidates;
      std::set<fs::path,decltype(less)> seen(less);
      const auto add=[&](fs::path path) {path=path.lexically_normal();if(seen.insert(path).second)candidates.push_back(std::move(path));};
      add(source/canonical);
      add(source/FromUtf8(package.package_name));add(source);
      // Fixed-depth discovery covers extracted STFS folders and Xbox content
      // trees without searching the drive or relying on a container's filename.
      const auto title=canonical.parent_path().parent_path().filename();
      const std::array parents{source,source/"00000002",source/title/"00000002",source/canonical.parent_path()};
      for(const auto& parent:parents) {
        unlinked(parent);
        if(!fs::is_directory(parent))continue;
        unsigned count=0;
        for(const auto& entry:fs::directory_iterator(parent)) {
          if(++count>64)throw std::runtime_error("Too many DLC folders; select a more specific DLC directory");
          if(!IsLinkedPath(entry.path()) &&
             (entry.is_directory() || entry.is_regular_file()))add(entry.path());
        }
      }
      unsigned best_present=0;
      for(const auto& directory:candidates) {
        unlinked(directory);
        if(fs::is_regular_file(directory)) {
          auto candidate=InspectStfs(package,directory,level);
          if(candidate.state==DataState::Verified || candidate.state==DataState::Unverified){result=std::move(candidate);break;}
          if(candidate.state!=DataState::Missing && result.state==DataState::Missing)result=std::move(candidate);
          continue;
        }
        if(!fs::is_directory(directory))continue;
        unsigned present=0;
        for(const auto& expected:package.files) {
          const auto file=directory/ContentRelativePath(package,expected);unlinked(file);
          if(fs::is_regular_file(file))++present;
        }
        if(!present && directory!=source/canonical)continue;
        ContentInspection candidate;candidate.id=package.id;candidate.name=package.name;candidate.directory=directory;
        std::set<fs::path,decltype(less)> expected_paths(less);
        for(const auto& expected:package.files) {
          ++candidate.files_checked;
          auto relative=ContentRelativePath(package,expected);
          const auto file=DataChild(directory,Utf8(relative));
          expected_paths.insert(relative.make_preferred());
          if(!fs::is_regular_file(file)) {candidate.problems.push_back("missing: "+Utf8(file));continue;}
          if(fs::file_size(file)!=expected.bytes) {candidate.problems.push_back("size: "+Utf8(file));continue;}
          if(level==CheckLevel::Full) {
            ++candidate.hashes_checked;
            if(FileDigest(file,cache)!=expected.sha256 || fs::file_size(file)!=expected.bytes)candidate.problems.push_back("sha256: "+Utf8(file));
          }
        }
        unsigned entries=0;
        for(const auto& entry:fs::recursive_directory_iterator(directory)) {
          if(++entries>1024)throw std::runtime_error("Too many files in DLC payload directory");
          unlinked(entry.path());
          if(!entry.is_directory() && !expected_paths.contains(entry.path().lexically_relative(directory).make_preferred()))
            candidate.problems.push_back("unexpected: "+Utf8(entry.path()));
        }
        candidate.state=candidate.problems.empty()?(level==CheckLevel::Full?DataState::Verified:DataState::Unverified):DataState::Incomplete;
        if(candidate.problems.empty()) {result=std::move(candidate);break;}
        if(result.state==DataState::Missing || present>best_present) {result=std::move(candidate);best_present=present;}
      }
      if(result.state==DataState::Missing && !package.files.empty()) {
        // Bounded structural hints for extra extraction wrappers. These paths
        // are not accepted or mounted until the player selects and verifies one.
        unsigned entries=0;
        for(auto it=fs::recursive_directory_iterator(source);it!=fs::recursive_directory_iterator() && entries<256;++it,++entries) {
          if(IsLinkedPath(it->path())) {it.disable_recursion_pending();continue;}
          if(it.depth()>=5)it.disable_recursion_pending();
          if(!it->is_directory() || seen.contains(it->path().lexically_normal()))continue;
          const auto marker=it->path()/ContentRelativePath(package,package.files.front());
          unlinked(marker);
          if(!fs::is_regular_file(marker))continue;
          result.state=DataState::Nested;result.directory=it->path();
          result.problems.push_back("Set [game."+std::string(game.id)+"] dlc_dir to: "+Utf8(it->path()));
          break;
        }
      }
    } catch (const std::exception& error) {
      result.state = DataState::Invalid; result.problems.push_back(error.what());
    }
    results.push_back(std::move(result));
  }
  return results;
}
}  // namespace cave
