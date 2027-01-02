#pragma once
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kt::content { class Sfo; }
namespace cave {
namespace fs = std::filesystem;
class VerificationCache;
struct DataFile {
  std::string_view path;
  uint64_t bytes;
  std::string_view sha256;
  bool program;
  std::string_view program_fingerprint{};
};
struct ContentPackage {
  std::string_view id, name, directory, package_name;
  uint32_t title_id;
  std::span<const DataFile> files;
  std::string_view native_name{};
};
struct DataVariant {
  std::string_view id, version, layout, entry;
  std::span<const DataFile> files;
  std::span<const std::string_view> forbidden_files;
  std::string_view title_id{};
  std::span<const DataFile> export_metadata{};
};
struct XexTitlePatch {
  DataFile file;
  std::uint64_t padded_bytes{};
  std::string_view padded_sha256{};
  std::string_view HashForSize(std::uint64_t bytes) const {
    if (bytes == file.bytes) return file.sha256;
    return bytes == padded_bytes ? padded_sha256 : std::string_view{};
  }
};
struct XexTitleUpdate {
  std::string_view id, version, executable;
  std::uint32_t title_id;
  DataFile container;
  std::span<const XexTitlePatch> patches;
};
struct Game {
  std::string_view id, name, backend, data_dir, executable;
  bool integrated, coming_soon;
  std::span<const DataFile> files;
  std::span<const std::string_view> runtime_files;
  std::span<const ContentPackage> content{};
  bool community_supported{true};
  std::span<const std::string_view> forbidden_files{};
  std::string_view name_japanese{};
  std::span<const DataVariant> variants{};
  const XexTitleUpdate* title_update{};
  std::string_view DisplayName() const { return name_japanese.empty() ? name : name_japanese; }
};
std::span<const Game> Catalogue();
const Game& FindGame(std::string_view id);
// The root program identifies the version. Full inspection also validates
// its companion programs, resources and forbidden files.
const DataVariant* MatchRootProgram(const Game& game,uint64_t bytes,std::string_view sha256,
                                   std::string_view program_fingerprint={});
const DataVariant* IdentifyDataVariant(const Game& game,const fs::path& data,uint32_t* hashes=nullptr,VerificationCache* cache=nullptr);
std::string_view Ps4OverlayVersion(const fs::path& data,const kt::content::Sfo& metadata,bool merged);
std::span<const DataFile> DataFiles(const Game& game,std::string_view variant);
std::string Sha256(const fs::path& file);
std::string Sha256Range(std::istream& stream,uint64_t size,uint64_t offset,uint64_t bytes);
std::string Sha256Range(const fs::path& file,uint64_t offset,uint64_t bytes);
std::string Utf8(const fs::path& path);
fs::path FromUtf8(std::string_view text);

enum class CheckLevel { Quick, Programs, Full };
enum class TitleUpdateInput { ContainerOrPatches, PatchesOnly };
enum class DataState { Missing, Incomplete, Unsupported, Unverified, Verified, Unknown, Invalid, Nested, RawDisc };
std::string_view Name(DataState state);
struct Inspection {
  std::string game, state, reason;
  DataState data_state{DataState::Unknown};
  fs::path data_dir;
  fs::path disc_image;
  uint32_t files_checked{}, hashes_checked{};
  std::vector<std::string> problems, missing_runtime;
  // Structural hints only: none of these candidates has passed validation.
  std::vector<std::string> candidate_roots;
  std::string variant, version, layout;
};
bool PackageIncludesGame(const fs::path& root, std::string_view game);
struct RuntimeIssue { std::string path, kind; uint32_t error{}; };
std::vector<RuntimeIssue> InspectRuntime(const Game& game, const fs::path& root, bool check_readable=true);
std::string RuntimeDiagnostic(const Game& game, const fs::path& root);
// Verifies game inputs independently of platform-specific runtime installation.
Inspection InspectData(const Game& game,const fs::path& collection_root,const fs::path& data_dir,
                       CheckLevel level,VerificationCache* cache=nullptr,
                       TitleUpdateInput title_update=TitleUpdateInput::ContainerOrPatches);
Inspection Inspect(const Game& game, const fs::path& collection_root,
                   const fs::path& data_dir, CheckLevel level,VerificationCache* cache=nullptr,
                   TitleUpdateInput title_update=TitleUpdateInput::ContainerOrPatches);
struct ContentInspection {
  std::string id, name;
  DataState state{DataState::Missing};
  uint32_t files_checked{}, hashes_checked{};
  std::vector<std::string> problems;
  fs::path directory;
  fs::path container; // Nonempty for a raw LIVE/PIRS input; directory is its parent.
};
// Manifest paths remain canonical for packaging; input folders need not be.
fs::path ContentRelativePath(const ContentPackage& package, const DataFile& file);
// Optional packages are independent of base-game readiness. Only a Full result
// with state Verified may be exposed to the guest content manager.
std::vector<ContentInspection> InspectContent(const Game& game, const fs::path& source,
                                              CheckLevel level,VerificationCache* cache=nullptr);
}  // namespace cave
