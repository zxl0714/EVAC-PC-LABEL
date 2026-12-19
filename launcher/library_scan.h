#pragma once
#include "launcher/inspection_queue.h"
#include "launcher/library_view.h"
#include "common/settings.h"
#include "common/verification_cache.h"
#ifdef __linux__
#include "launcher/native_provider.h"
#endif

namespace cave::launcher {
// One serial pass shares its config snapshot and file identity cache. The UI
// only swaps the shared_ptr. All filesystem work happens on the scan worker.
class LibraryScan {
 public:
  explicit LibraryScan(fs::path root):root_(std::move(root)) {}

  Row Read(size_t index) {
    const auto& game=LauncherCatalogue()[index];
    Row row;
    row.inspection.game=game.id;
    if(game.coming_soon) {
      row.inspection.state="coming_soon";
      return row;
    }
    try {
      if(!ini_)ini_=Ini::Load(ConfigPath(root_));
      const auto& ini=*ini_;
      const auto data=ini.DataDirectory(game);
#ifdef __linux__
      if(const auto* choice=ini.Get("game."+std::string(game.id),"linux_provider"))
        row.configuredProvider=!choice->text.empty() && choice->text!="evac";
      row.provider=NativeChoice(nativeRegistry.providers,ini,game.id,game.backend=="external");
      if(row.provider && (game.backend=="external" || PackageIncludesGame(root_,game.id))) {
        row.inspection.data_dir=Resolve(root_,data);
        try {
          const auto launch=InspectNative(*row.provider,root_,data);
          row.inspection.data_dir=launch.data;
          row.inspection.state="needs_verification";
          row.inspection.data_state=DataState::Unverified;
        } catch(const std::exception& error) {
          row.inspection.state="provider_setup";
          row.inspection.reason=error.what();
        }
        return row;
      }
#else
      if(game.integrated)(void)ResolveSettings(ini,game.id);
#endif
      if(const auto* arcade=FindArcadeRecomp(game.id)) {
        row.inspection=InspectArcadeRecomp(*arcade,root_,data);
      } else {
        // Quick checks only hash version selectors and disc boot programs.
        // Don't open the digest store for a simple file layout.
        if(!cache_ && (!game.variants.empty() || game.backend=="ps2"))
          cache_.emplace(root_);
        row.inspection=Inspect(game,root_,data,CheckLevel::Quick,cache_?&*cache_:nullptr);
        if(game.id=="daioujou")
          row.arrange=daioujou::InspectArrangeMusic(row.inspection.data_dir,CheckLevel::Quick);
        if(cache_)cache_->Flush();
      }
    } catch(const std::exception& error) {
      row.inspection.state="invalid_config";
      row.inspection.reason=error.what();
    }
    return row;
  }

 private:
  fs::path root_;
  std::optional<Ini> ini_;
  std::optional<VerificationCache> cache_;
};

// Preview generation is synchronous and has no interactive event loop.
inline std::vector<Row> PreviewRows(const fs::path& root) {
  LibraryScan scan(root);
  std::vector<Row> rows;
  for(size_t i=0;i<LauncherCatalogue().size();++i)rows.push_back(scan.Read(i));
  return rows;
}
}
