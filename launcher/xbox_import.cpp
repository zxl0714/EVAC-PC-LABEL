#include "launcher/xbox_import.h"
#include "common/stfs.h"
#include "tools/xbox360-extract/extract.h"

namespace cave::launcher {
CopyResult ImportXboxGame(const fs::path& root,const Game& game,const fs::path& file,
                          const CopyProgress& progress,const std::atomic_bool& cancelled) {
  if(game.backend!="xbox360")throw std::invalid_argument("Select an Xbox 360 game");
  return ExtractDataToCollection(root,game,file,[&](const fs::path& directory) {
    if(game.id=="guwange") {
      StfsPackage package(file,true,kStfsArcadeGame);
      package.Extract(directory);
    } else {
      xboxextract::Extract({file,directory},[&](const xboxextract::Progress& p) {
        if(progress)progress(p.done,p.total);
      },cancelled);
    }
  },[&]{return cancelled.load();});
}
}
