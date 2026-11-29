#include "launcher/xbox_import.h"
#include "common/paths.h"
#include "common/settings.h"
#include <array>
#include <iostream>

using namespace cave;

int main(int argc,char** argv) {
  if(argc!=8)return 2;
  try {
    const fs::path source=argv[2],root=argv[3];
    const std::string_view id=argv[1],mode=argv[7];
    const auto destination="game-data/"+std::string(id);
    const std::array manifest{DataFile{argv[4],std::stoull(argv[5]),argv[6],false}};
    const Game game{.id=id,.name=id,.backend="xbox360",.data_dir=destination,
                    .executable="test",.integrated=true,.coming_soon=false,.files=manifest,.runtime_files={}};
    std::atomic_bool cancelled{};
    const auto result=launcher::ImportXboxGame(root,game,source,[&](uint64_t done,uint64_t) {
      if(done && mode=="cancel")cancelled=true;
    },cancelled);
    const auto configured=Resolve(root,Ini::Load(ConfigPath(root)).DataDirectory(game));
    if(configured!=result.directory || !result.files || !result.bytes)
      throw std::runtime_error("Invalid import result or configured directory");
    std::cout<<result.files<<" files, "<<result.bytes<<" bytes\n";
    return 0;
  } catch(const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
  }
}
