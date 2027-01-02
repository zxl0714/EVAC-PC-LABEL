#include "common/launch.h"
#include "common/title_update.h"
#include "common/catalogue.h"
#include "common/verification_cache.h"
#include "common/paths.h"
#include "common/stfs.h"
#include "common/ps2_data.h"
#include "common/ps4_program.h"
#include "backends/ps4/content/sfo.h"
#ifdef _WIN32
#include <Windows.h>
#include <bcrypt.h>
#endif
#include <array>
#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

namespace cave {
#ifdef _WIN32
std::string Sha256(const fs::path& file) { return Sha256Range(file,0,fs::file_size(file)); }
std::string Sha256Range(const fs::path& file,uint64_t offset,uint64_t bytes) {
  std::ifstream input(file,std::ios::binary);
  if(!input)throw std::runtime_error("Cannot open file for SHA-256");
  return Sha256Range(input,fs::file_size(file),offset,bytes);
}
std::string Sha256Range(std::istream& stream,uint64_t size,uint64_t offset,uint64_t bytes) {
  struct Handles {
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    ~Handles() {
      if (hash) BCryptDestroyHash(hash);
      if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    }
  } handles;
  if (BCryptOpenAlgorithmProvider(&handles.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
      BCryptCreateHash(handles.algorithm, &handles.hash, nullptr, 0, nullptr, 0, 0) < 0)
    throw std::runtime_error("Cannot initialize SHA-256");
  stream.clear();
  if(offset>size || bytes>size-offset)throw std::runtime_error("SHA-256 range exceeds file");
  stream.seekg(static_cast<std::streamoff>(offset));
  std::array<char, 65536> block;
  while (bytes) {
    const auto count=static_cast<std::streamsize>(std::min<uint64_t>(block.size(),bytes));
    stream.read(block.data(), count);
    if(!stream || stream.gcount()!=count)throw std::runtime_error("File read failed during SHA-256");
    if (BCryptHashData(handles.hash, reinterpret_cast<PUCHAR>(block.data()), ULONG(count), 0) < 0)
      throw std::runtime_error("SHA-256 failed");
    bytes-=count;
  }
  std::array<unsigned char, 32> hash{};
  if (BCryptFinishHash(handles.hash, hash.data(), ULONG(hash.size()), 0) < 0) throw std::runtime_error("SHA-256 finish failed");
  constexpr char digits[] = "0123456789abcdef";
  std::string output;
  for (auto byte : hash) { output += digits[byte >> 4]; output += digits[byte & 15]; }
  return output;
}
#endif
namespace {
std::string_view RootEntry(const Game& game) {
  for(const auto& file:game.files)
    if(file.program && (file.path=="default.xex" || file.path=="eboot.bin"))return file.path;
  return {};
}
std::vector<std::string> NestedRoots(const fs::path& root,std::string_view entry) {
  std::vector<std::string> result;
  if(entry.empty() || !fs::is_directory(root))return result;
  const auto finish=[&] {std::sort(result.begin(),result.end());return result;};
  struct Folder {fs::path path;unsigned depth;};
  std::vector<Folder> folders{{root,0}};
  unsigned examined=0;
  // A hint must not become an unbounded disk scan or traverse downloaded links.
  // Look at two wrapper levels, at most 64 folders and 512 directory entries.
  for(size_t next=0;next<folders.size() && next<64;++next) {
    const auto folder=folders[next];
    std::error_code error;
    fs::directory_iterator iterator(folder.path,fs::directory_options::skip_permission_denied,error),end;
    for(;!error && iterator!=end;iterator.increment(error)) {
      if(++examined>512)return finish();
      const auto& item=*iterator;
      std::error_code status_error;
      if(!item.is_directory(status_error) || IsLinkedPath(item.path()))continue;
      const auto raw_candidate=item.path()/FromUtf8(entry);
      if(fs::is_regular_file(raw_candidate,status_error) && !IsLinkedPath(raw_candidate)) {
        const auto candidate=DataChild(root,Utf8(raw_candidate.lexically_relative(root)));
        result.push_back(Utf8(candidate.parent_path()));
      }
      if(result.size()>=4)return finish();
      if(folder.depth+1<2 && folders.size()<64)folders.push_back({item.path(),folder.depth+1});
    }
  }
  return finish();
}
bool IsIsoFile(const fs::path& path) {
  auto extension=path.extension().native();
  for(auto& c:extension)if(c>='A' && c<='Z')c+=('a'-'A');
  return extension==fs::path(".iso").native() && fs::is_regular_file(path);
}
void ReportPs4Disc(Inspection& result,const fs::path& path) {
  result.data_state=DataState::RawDisc;
  result.disc_image=path;
  result.reason="PS4 ISO detected. Select the decrypted game folder containing eboot.bin and sce_sys/param.sfo.";
  result.problems.insert(result.problems.begin(),"disc image: "+Utf8(path.filename()));
}
const DataFile* RootProgram(const DataVariant& variant) {
  const auto entry=std::ranges::find(variant.files,variant.entry,&DataFile::path);
  return entry==variant.files.end() || !entry->program?nullptr:&*entry;
}
std::optional<kt::content::Sfo> ReadAppMetadata(const fs::path& path) {
  constexpr uintmax_t max_bytes=1024*1024;
  if(!fs::is_regular_file(path))return {};
  const auto bytes=fs::file_size(path);
  if(bytes<20 || bytes>max_bytes)return {};
  std::ifstream input(path,std::ios::binary);
  std::vector<std::byte> data(static_cast<size_t>(bytes));
  if(!input.read(reinterpret_cast<char*>(data.data()),static_cast<std::streamsize>(bytes)))return {};
  if(input.peek()!=std::char_traits<char>::eof())return {};
  try {return kt::content::Sfo::Parse(data);}
  catch(const std::runtime_error&) {return {};}
}
bool MatchesAppMetadata(const DataVariant& variant,const kt::content::Sfo& metadata) {
  const auto category=metadata.Text("CATEGORY");
  const auto content_id=metadata.Text("CONTENT_ID");
  const auto version=metadata.Text("APP_VER");
  if(metadata.Text("TITLE_ID")!=variant.title_id || metadata.Integer("APP_TYPE")!=1 ||
     !content_id || !kt::content::ValidContentIdentity(variant.title_id,*content_id) || !version)return false;
  if(category=="gp") {
    // A firmware-only overlay has its own package revision. The identified
    // root, companion programs and game archives establish the game version.
    const auto digits=[](std::string_view part) {return part.find_first_not_of("0123456789")==part.npos;};
    const std::string_view revision=*version;
    return revision.size()==5 && revision[2]=='.' && digits(revision.substr(0,2)) && digits(revision.substr(3));
  }
  return category=="gd" && *version==variant.version;
}
const DataVariant* MatchPs4Export(const Game& game,const fs::path& data,std::string_view fingerprint,
                                 uint32_t* hashes,VerificationCache* cache) {
  std::map<std::string_view,std::string> metadata_hashes;
  const auto read_metadata_digest=[&](const DataFile& identity) {
    auto& digest=metadata_hashes[identity.path];
    if(!digest.empty())return digest==identity.sha256;
    try {
      const auto path=DataChild(data,identity.path);
      if(!fs::is_regular_file(path) || fs::file_size(path)!=identity.bytes)return false;
      digest=FileDigest(path,cache);
      if(hashes)++*hashes;
      return digest==identity.sha256;
    } catch(const std::exception&) {return false;} // Optional export provenance.
  };
  const DataVariant* version{};
  const DataVariant* known_export{};
  bool ambiguous_export=false;
  for(const auto& variant:game.variants) {
    const auto* entry=RootProgram(variant);
    if(!entry || entry->program_fingerprint!=fingerprint)continue;
    // Generated aliases for one fingerprint share the same application and
    // runtime inputs. Use the first for an export we have not seen before.
    if(!version && !variant.title_id.empty())version=&variant;
    if(variant.export_metadata.empty() || !std::ranges::all_of(variant.export_metadata,read_metadata_digest))continue;
    ambiguous_export|=known_export!=nullptr;
    known_export=&variant;
  }
  return known_export && !ambiguous_export?known_export:version;
}
}
const DataVariant* MatchRootProgram(const Game& game,uint64_t bytes,std::string_view sha256,
                                    std::string_view fingerprint) {
  const DataVariant* match{};
  if(!sha256.empty())for(const auto& variant:game.variants) {
    const auto* entry=RootProgram(variant);
    if(entry && bytes==entry->bytes && sha256==entry->sha256) {
      if(match)return nullptr;
      match=&variant;
    }
  }
  if(match)return match;
  for(const auto& variant:game.variants) {
    const auto* entry=RootProgram(variant);
    if(entry && game.backend=="ps4" && !fingerprint.empty() && fingerprint==entry->program_fingerprint) {
      if(match)return nullptr; // Same program in two packages: use package metadata below.
      match=&variant;
    }
  }
  return match;
}
const DataVariant* IdentifyDataVariant(const Game& game,const fs::path& data,uint32_t* hashes,VerificationCache* cache) {
  if(game.variants.empty())return nullptr;
  const auto path=DataChild(data,game.variants.front().entry);
  if(!fs::is_regular_file(path))return nullptr;
  const auto bytes=fs::file_size(path);
  bool same_size=false,known_fingerprint=false;
  for(const auto& variant:game.variants) {
    if(const auto* entry=RootProgram(variant)) {
      same_size|=entry->bytes==bytes;
      known_fingerprint|=!entry->program_fingerprint.empty();
    }
  }
  const DataVariant* match{};
  if(same_size) {
    match=MatchRootProgram(game,bytes,FileDigest(path,cache));
    if(hashes)++*hashes;
  }
  if(!match && game.backend=="ps4" && known_fingerprint) {
    const auto fingerprint=ps4::ProgramFingerprint(path);
    match=MatchRootProgram(game,bytes,{},fingerprint);
    if(hashes)++*hashes;
    if(!match && !fingerprint.empty())match=MatchPs4Export(game,data,fingerprint,hashes,cache);
  }
  return match && fs::file_size(path)==bytes?match:nullptr;
}
std::span<const DataFile> DataFiles(const Game& game,std::string_view variant) {
  if(game.variants.empty() && (variant.empty() || (game.title_update && variant == game.title_update->id)))
    return game.files;
  for(const auto& item:game.variants)if(item.id==variant)return item.files;
  throw std::runtime_error("Unknown game-data variant");
}
std::string_view Ps4OverlayVersion(const fs::path& data,const kt::content::Sfo& metadata,bool merged) {
  if(metadata.Text("CATEGORY")!="gp")return {};
  const auto title=metadata.Text("TITLE_ID");
  for(const auto& game:Catalogue()) {
    if(game.backend!="ps4" || !std::ranges::any_of(game.variants,[&](const auto& v){return title==v.title_id;}))continue;
    const auto* variant=IdentifyDataVariant(game,data);
    if(variant && variant->layout==(merged?"merged-patch":"base") && MatchesAppMetadata(*variant,metadata))return variant->version;
  }
  return {};
}
#ifdef _WIN32
std::vector<RuntimeIssue> InspectRuntime(const Game& game, const fs::path& root, bool check_readable) {
  std::vector<RuntimeIssue> result;
  for (auto relative : game.runtime_files) {
    const auto path = DataChild(root, relative);
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
      const auto error = GetLastError();
      result.push_back({std::string(relative), error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? "missing" : "unreadable", error});
    } else if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
      result.push_back({std::string(relative), "not_file", ERROR_DIRECTORY});
    } else if (check_readable) {
      const auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (file == INVALID_HANDLE_VALUE) result.push_back({std::string(relative), "unreadable", GetLastError()});
      else CloseHandle(file);
    }
  }
  return result;
}
std::string RuntimeDiagnostic(const Game& game, const fs::path& root) {
  std::string result = "game=" + std::string(game.id) + "\ncollection=" + Utf8(fs::absolute(root)) + "\n";
  const auto issues = InspectRuntime(game, root);
  if (issues.empty()) result += "runtime_files=readable\n";
  for (const auto& issue : issues)
    result += issue.kind + " | Windows=" + std::to_string(issue.error) + " | " + Utf8(DataChild(root, issue.path)) + "\n";
  return result;
}
#endif
Inspection InspectData(const Game& game, const fs::path& collection_root, const fs::path& data_dir, CheckLevel level,
                   VerificationCache* cache, TitleUpdateInput title_update) {
  Inspection result;
  result.game = game.id;
  if (game.coming_soon) { result.state = "coming_soon"; result.reason = "Coming Soon"; return result; }
  try {
    const auto paths = Paths(collection_root, game.id, data_dir);
    ValidateOutputs(paths);
    result.data_dir = paths.data;
    if (game.files.empty()) {
      result.state = "not_integrated";
      result.reason = "Backend and data manifest not integrated";
      return result;
    }
    if(level==CheckLevel::Quick && !fs::exists(paths.data))result.data_state=DataState::Missing;
    else if(game.backend=="ps2")InspectPs2Disc(game,paths.data,level,result,cache);
    else if(game.backend=="ps4" && IsIsoFile(paths.data))ReportPs4Disc(result,paths.data);
    else {
    const auto* variant=IdentifyDataVariant(game,paths.data,&result.hashes_checked,cache);
    const auto files=variant?variant->files:game.files;
    const auto forbidden=variant?variant->forbidden_files:game.forbidden_files;
    if(variant) {result.variant=variant->id;result.version=variant->version;result.layout=variant->layout;}
    uint32_t present = 0;
    bool incomplete = false, unsupported = !game.variants.empty() && !variant &&
        fs::is_regular_file(DataChild(paths.data,game.variants.front().entry));
    if(unsupported)result.problems.push_back("unrecognized root program version: "+std::string(game.variants.front().entry));
    for (const auto relative : forbidden) {
      if (fs::exists(DataChild(paths.data, relative))) {
        unsupported = true;
        result.problems.push_back("unsupported companion: " + std::string(relative));
      }
    }
    for (const auto& expected : files) {
      auto file = DataChild(paths.data, expected.path);
      ++result.files_checked;
      // One metadata query covers both type and length for ordinary files.
      // Preserve the filesystem fallback for special entries and diagnostics.
      std::optional<uint64_t> listed_size;
#ifdef _WIN32
      WIN32_FILE_ATTRIBUTE_DATA attributes{};
      if(level==CheckLevel::Quick && GetFileAttributesExW(file.c_str(),GetFileExInfoStandard,&attributes) &&
         !(attributes.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE)))
        listed_size=(uint64_t(attributes.nFileSizeHigh)<<32)|attributes.nFileSizeLow;
#endif
      if (!listed_size && !fs::is_regular_file(file)) {
        incomplete = true;
        result.problems.push_back("missing: " + std::string(expected.path));
        continue;
      }
      ++present;
      if(variant && !variant->title_id.empty() && expected.path=="sce_sys/param.sfo") {
        const auto metadata=ReadAppMetadata(file);
        if(!metadata) {
          incomplete=true;
          result.problems.push_back("unreadable: sce_sys/param.sfo");
        } else if(!MatchesAppMetadata(*variant,*metadata)) {
          unsupported=true;
          result.problems.push_back("application identity: sce_sys/param.sfo");
        }
        continue;
      }
      const auto before = listed_size ? *listed_size : fs::file_size(file);
      const bool same_size=before==expected.bytes;
      const bool check_hash=level==CheckLevel::Full || (level==CheckLevel::Programs && expected.program);
      bool matches=same_size;
      if(same_size && check_hash) {
        ++result.hashes_checked;
        matches=FileDigest(file,cache)==expected.sha256;
      }
      if(!matches && game.backend=="ps4" && !expected.program_fingerprint.empty()) {
        ++result.hashes_checked;
        matches=ps4::ProgramFingerprint(file)==expected.program_fingerprint;
      }
      if(!matches || ((check_hash || !same_size) && fs::file_size(file)!=before)) {
        incomplete=true;unsupported|=expected.program;
        result.problems.push_back(std::string(same_size?"sha256: ":"size: ")+std::string(expected.path));
      }
    }
    if (present != 0 && game.title_update) {
      const auto& update = *game.title_update;
      const auto has_patches = std::ranges::any_of(update.patches, [&](const XexTitlePatch& patch) {
        return fs::exists(DataChild(paths.data, patch.file.path));
      });
      const auto has_container = !has_patches && title_update == TitleUpdateInput::ContainerOrPatches &&
          fs::exists(DataChild(paths.data, update.container.path));
      if (has_container || has_patches) {
        result.variant = update.id;
        result.version = update.version;
        result.layout = "title-update";
        const auto verify_update_file = [&](const XexTitlePatch& patch) {
          const auto name = std::string(patch.file.path);
          const auto path = DataChild(paths.data, name);
          ++result.files_checked;
          if (!fs::is_regular_file(path)) {
            incomplete = true;
            result.problems.push_back("missing title update file: " + name);
            return;
          }
          const auto hash = patch.HashForSize(fs::file_size(path));
          if (hash.empty()) {
            unsupported = true;
            result.problems.push_back("incorrect title update size: " + name);
          } else if (level != CheckLevel::Quick) {
            ++result.hashes_checked;
            if (FileDigest(path, cache) != hash) {
              unsupported = true;
              result.problems.push_back("unrecognized title update: " + name);
            }
          }
        };
        if (has_container) verify_update_file(XexTitlePatch{update.container});
        if (has_patches) for (const auto& patch : update.patches) verify_update_file(patch);
      }
    }
    const auto entry=RootEntry(game);
    if(!unsupported && !entry.empty() && !fs::is_regular_file(DataChild(paths.data,entry))) {
      result.candidate_roots=NestedRoots(paths.data,entry);
      if(!result.candidate_roots.empty()) {
        result.reason="Select the extracted game root containing "+std::string(entry)+"; nested entries are not yet verified.";
        result.problems.insert(result.problems.begin(),"select directory: "+result.candidate_roots.front());
      }
    }
    if (!result.candidate_roots.empty()) result.data_state = DataState::Nested;
    else if (unsupported) result.data_state = DataState::Unsupported;
    else if (!present) result.data_state = DataState::Missing;
    else if (incomplete) result.data_state = DataState::Incomplete;
    else if (level == CheckLevel::Full) result.data_state = DataState::Verified;
    else result.data_state = DataState::Unverified;
    if (result.data_state==DataState::Missing && game.backend=="ps4" && fs::is_directory(paths.data)) {
      for (const auto& item:fs::directory_iterator(paths.data)) {
        if (IsIsoFile(item.path())) {ReportPs4Disc(result,item.path());break;}
      }
    }
    }
    result.state = Name(result.data_state);
    if (result.reason.empty()) result.reason = result.state;
  } catch (const std::exception& error) {
    result.state = "invalid_path";
    result.data_state = DataState::Invalid;
    result.reason = error.what();
  }
  return result;
}
bool PackageIncludesGame(const fs::path& root, std::string_view game) {
  const auto path=root/"runtime"/"included-games.txt";
  if(!fs::exists(path))return true;  // Development trees and older packages.
  std::ifstream input(path);
  if(!input)throw std::runtime_error("Cannot read the packaged game list");
  std::string id;
  while(std::getline(input,id)) {
    if(!id.empty() && id.back()=='\r')id.pop_back();
    if(id==game)return true;
  }
  return false;
}
Inspection Inspect(const Game& game,const fs::path& root,const fs::path& data,CheckLevel level,
                   VerificationCache* cache,TitleUpdateInput title_update) {
  if(!PackageIncludesGame(root,game.id)) {
    Inspection result;
    result.game=game.id;
    result.state="not_built";
    result.reason="This build does not include this game";
    result.data_dir=Resolve(root,data);
    return result;
  }
  auto result=InspectData(game,root,data,level,cache,title_update);
  if(game.coming_soon || game.files.empty() || result.data_state==DataState::Invalid)return result;
  try {
#ifdef _WIN32
    // Browsing only needs presence and type. Launch and diagnostics still test read access.
    for(const auto& issue:InspectRuntime(game,fs::absolute(root),level!=CheckLevel::Quick))result.missing_runtime.push_back(issue.path);
#else
    auto program=DataChild(fs::absolute(root),game.executable);
    program.replace_extension();
    if(!fs::is_regular_file(program))result.missing_runtime.push_back(Utf8(program));
#endif
    if(!game.integrated) {
      result.state="not_integrated";result.reason="Collection backend not integrated";
    } else if(result.data_state==DataState::Verified || result.data_state==DataState::Unverified) {
      result.state=!result.missing_runtime.empty()?"missing_runtime":
          result.data_state==DataState::Verified?"ready":"needs_verification";
      if(result.reason==Name(result.data_state))result.reason=result.state;
    }
  } catch(const std::exception& error) {
    result.state="invalid_path";result.data_state=DataState::Invalid;result.reason=error.what();
  }
  return result;
}
Inspection InspectLaunchData(const Game& game, const fs::path& root, const fs::path& data,
                             CheckLevel level, VerificationCache& cache) {
  if (game.title_update && PackageIncludesGame(root,game.id)) {
    try {
      const auto paths = Paths(root, game.id, data);
      ValidateOutputs(paths);
      InstallTitleUpdate(game, paths.data, &cache);
    } catch (const std::exception& error) {
      auto inspection = Inspect(game, root, data, CheckLevel::Quick, &cache);
      if (inspection.data_state == DataState::Invalid) return inspection;
      inspection.state = "title_update_failed";
      inspection.data_state = DataState::Incomplete;
      inspection.reason = error.what();
      return inspection;
    }
  }
  return Inspect(game, root, data, level, &cache, TitleUpdateInput::PatchesOnly);
}
}  // namespace cave
