#include "common/data_import.h"
#include "common/settings.h"
#include "common/paths.h"
#include "tests/data_fixture.h"
#include <array>
#include <fstream>
#include <iostream>

using namespace cave;
namespace {
void Require(bool value,const char* reason) {if(!value)throw std::runtime_error(reason);}
template<class F> void Reject(F action,const char* reason) {
  bool rejected{};try {action();}catch(const std::exception&) {rejected=true;}Require(rejected,reason);
}
void Write(const fs::path& path,std::string_view value) {
  fs::create_directories(path.parent_path());std::ofstream output(path,std::ios::binary);output<<value;
  if(!output)throw std::runtime_error("Cannot write synthetic fixture");
}
void ArrangeCopyChecks(std::string_view id,const fs::path& existing_track,const fs::path& imported_track) {
  const auto destination="game-data/"+std::string(id);
  constexpr std::string_view hash="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
  const std::array files{DataFile{"main.bin",3,hash,true}};
  Game game{id,"Synthetic data","xbox360",destination,"unused.exe",true,false,files,{}};
  const fs::path track="X-Arrange"/existing_track;
  const auto music=std::string(1024*1024+1,'m');
  enum class Layout {Empty,DestinationMusic,Both};
  for(const auto layout:{Layout::Empty,Layout::DestinationMusic,Layout::Both}) {
    DataFixture fixture;Write(fixture.data/"main.bin","abc");
    const auto target=fixture.root/destination;
    fs::create_directories(target/track.parent_path());
    std::string original_hash;
    if(layout!=Layout::Empty) {
      Write(target/"README.txt","Game guide");
      Write(target/track,music);
      original_hash=Sha256(target/track);
      Write(target/"X-Arrange/README.txt","Music guide");
    }
    if(layout==Layout::Both) {
      Write(fixture.data/"x-arrange"/existing_track,music);
      Write(fixture.data/"x-arrange"/imported_track,"Imported track");
    }
    const auto result=CopyDataToCollection(fixture.root,game,fixture.data);
    Require(fs::is_directory(XArrangePath(target)) && Ini::ReadText(target/"main.bin")=="abc",
            "Import rejected a destination with an X Arrange folder");
    if(layout!=Layout::Empty) {
      Require(Sha256(XArrangePath(target,existing_track))==original_hash &&
              Ini::ReadText(XArrangePath(target,"README.txt"))=="Music guide" &&
              Sha256(result.guide_backup/track)==original_hash,
              "Import did not preserve and verify the original X Arrange files");
    }
    if(layout==Layout::Both)Require(Ini::ReadText(target/"x-arrange"/imported_track)=="Imported track",
            "Import lost the additional X Arrange file from the source");
  }
  for(const bool conflicting_track:{false,true}) {
    DataFixture fixture;Write(fixture.data/"main.bin","abc");
    const auto target=fixture.root/destination;
    Write(target/track,"Destination track");
    if(conflicting_track)Write(fixture.data/"x-arrange"/existing_track,"Different track");
    else Write(target/"eboot.bin","Existing game");
    const auto config=EnsureConfig(fixture.root);const auto before=Sha256(config);
    Reject([&]{CopyDataToCollection(fixture.root,game,fixture.data);},"Import accepted conflicting data");
    Require(Ini::ReadText(target/track)=="Destination track" && !fs::exists(target/"main.bin") &&
            Sha256(config)==before,"Rejected import changed the destination or config");
  }
}
}
int main() {
  try {
    ArrangeCopyChecks("ketsui","kkj_arr_stg1.xma","kkj_arr_stg2.xma");
    ArrangeCopyChecks("daioujou","ddo_bgm_WaveBank.xwb","ddo_bgm_SoundBank.xsb");
    DataFixture fixture;
    Write(fixture.data/"x-arrange/README.txt","Guide");
    Write(fixture.data/"X-Arrange/music.xma","Music");
    Require(Ini::ReadText(XArrangePath(fixture.data,"music.xma"))=="Music","A placement guide hid existing music");
  } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
