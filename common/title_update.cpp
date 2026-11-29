#include "common/title_update.h"
#include "common/paths.h"
#include "common/stfs.h"
#include "common/verification_cache.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#include <Windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cerrno>
#endif

namespace cave {
namespace {
bool PatchMatches(const fs::path& path, const XexTitlePatch& patch, VerificationCache* cache) {
  if (!fs::is_regular_file(path)) return false;
  const auto hash = patch.HashForSize(fs::file_size(path));
  return !hash.empty() && FileDigest(path, cache) == hash;
}
}
void InstallTitleUpdate(const Game& game, const fs::path& data, VerificationCache* cache) {
  const auto& update = *game.title_update;
  if (std::ranges::all_of(update.patches, [&](const auto& patch) {
      return fs::exists(DataChild(data, patch.file.path));
    })) return;
  const auto source = DataChild(data, update.container.path);
  if (!fs::exists(source)) return;

  for (const auto& file : game.files) {
    if (!file.program) continue;
    const auto path = DataChild(data, file.path);
    if (!fs::is_regular_file(path) || fs::file_size(path) != file.bytes || FileDigest(path,cache) != file.sha256)
      return;
  }
  if (!PatchMatches(source, XexTitlePatch{update.container}, cache))
    throw std::runtime_error("Unsupported title update: " + std::string(update.container.path));

  std::vector<const XexTitlePatch*> missing;
  for (const auto& patch : update.patches) {
    const auto path = DataChild(data, patch.file.path);
    if (!fs::exists(path)) missing.push_back(&patch);
    else if (!PatchMatches(path, patch, cache))
      throw std::runtime_error("Existing title update file differs from the supported update: " + std::string(patch.file.path));
  }
  if (missing.empty()) return;

  StfsPackage archive(source, true, kStfsTitleUpdate);
  if (archive.TitleId() != update.title_id || archive.Files().size() != update.patches.size() ||
      !std::ranges::all_of(update.patches, [&](const auto& patch) {
        return std::ranges::any_of(archive.Files(), [&](const auto& member) {
          return member.path == patch.file.path && member.bytes == patch.file.bytes &&
                 member.sha256 == patch.file.sha256;
        });
      })) throw std::runtime_error("Title update contents differ from the supported update");

  static std::atomic_uint64_t sequence{};
#ifdef _WIN32
  const auto process=GetCurrentProcessId();
  const auto ticks=GetTickCount64();
#else
  const auto process=getpid();
  const auto ticks=std::chrono::steady_clock::now().time_since_epoch().count();
#endif
  const auto staging = DataChild(data, ".tu-" + std::to_string(process) + "-" +
      std::to_string(ticks) + "-" + std::to_string(sequence++));
  if (!fs::create_directory(staging)) throw std::runtime_error("Cannot create title update staging directory");
  struct Cleanup {
    const fs::path& staging;
    ~Cleanup() {
      std::error_code error;
      if (fs::canonical(staging, error) == staging) fs::remove_all(staging, error);
    }
  } cleanup{staging};
  const auto payload = staging / "payload";
  archive.Extract(payload);
  for (const auto* patch : missing) {
    const auto path = DataChild(payload, patch->file.path);
    if (patch->padded_bytes > patch->file.bytes) {
      // Match the disc patch layout used by SDOJ-Recomp when preparing the shared data.
      const std::string padding(patch->padded_bytes - patch->file.bytes, '\0');
      std::ofstream output(path, std::ios::binary | std::ios::app);
      output.write(padding.data(), std::streamsize(padding.size()));
      output.close();
      if (!output) throw std::runtime_error("Cannot write title update padding");
    }
    if (!PatchMatches(path, *patch, nullptr)) throw std::runtime_error("Extracted title update failed verification");
  }
  for (const auto* patch : missing) {
    const auto target = data / FromUtf8(patch->file.path);
    const auto from=DataChild(payload,patch->file.path);
#ifdef _WIN32
    if (!MoveFileExW(from.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH)) {
      const auto error=GetLastError();
#else
    if (renameat2(AT_FDCWD,from.c_str(),AT_FDCWD,target.c_str(),RENAME_NOREPLACE)) {
      const auto error=errno;
#endif
      if (!PatchMatches(DataChild(data, patch->file.path), *patch, cache))
        throw std::runtime_error("Cannot install title update file " + std::string(patch->file.path) +
            " (error " + std::to_string(error) + ")");
    }
  }
}
}
