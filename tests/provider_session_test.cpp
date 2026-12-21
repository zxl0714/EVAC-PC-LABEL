#include "launcher/player_backup.h"
#include "common/community/sdk/client.h"
#include "common/community/sdk/evac.h"
#include <iostream>

using namespace cave;
using namespace cave::launcher;
using Json=nlohmann::json;
void Check(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
template<class F> void Reject(F f) {
  try { f(); }catch(const std::exception&) {return;}
  throw std::runtime_error("Unexpected success");
}
void SetContext(const std::string& value) {
#ifdef _WIN32
  Check(!_putenv_s("EVAC_COMMUNITY_V1",value.c_str()),"environment");
#else
  Check(!setenv("EVAC_COMMUNITY_V1",value.c_str(),1),"environment");
#endif
}
void Write(const fs::path& file,const std::string& bytes) {
  fs::create_directories(file.parent_path());
  std::ofstream out(file,std::ios::binary);out<<bytes;out.close();
  Check(bool(out),"fixture write");
}
int main(int argc,char** argv) {
  try {
    Check(argc==2,"catalogue argument");
    const auto root=fs::canonical(backup::Unique(fs::temp_directory_path(),"evac-provider-test-"));
    struct Cleanup { fs::path root;~Cleanup(){std::error_code ec;fs::remove_all(root,ec);} } cleanup{root};
    const auto data=root/"user-data";
    EnsureConfig(root);
    auto doc=Json::parse(std::ifstream(argv[1]));
    auto baseline=ReadRegistry(root,Catalogue(),doc.dump());
    Check(baseline.bundled.size()==6 && baseline.providers.size()==2,"duplicate bundled entries");
    doc["bundled"]=Json::array({{{"id","cerroverb.futari"},{"repository","cerroverb/next"},
        {"builds",{{"windows-x64","next.exe"}}}},{{"id","eandis.sdoj"},{"repository","eandis/next"}}});
    auto cache=data/"providers-online.cache";
    Write(cache,std::string(kCatalogueUrl)+"\n"+doc.dump());
    nativeRegistry=ReadRegistry(root,Catalogue());
    Check(BundledProvider("sdoj",Adapter::Sdoj).repository=="eandis/next" &&
          nativeRegistry.providers.front().builds.contains("windows-x64") &&
          nativeRegistry.providers.front().builds.contains("linux-x64"),"offline bundled override");
    auto bad=doc;
    bad["bundled"][0]["directory"]="new-path";
    Reject([&]{ReadRegistry(root,Catalogue(),bad.dump());});
    bad=doc;bad["bundled"][0]["repository"]="stranger/next";
    Reject([&]{ReadRegistry(root,Catalogue(),bad.dump());});
    Write(cache,std::string(kCatalogueUrl)+"\n"+bad.dump());
    Check(ReadRegistry(root,Catalogue()).providers.front().repository=="cerroverb/futari-linux","offline fallback");
    auto& providers=doc["providers"];
    for(std::string id:{"one","two","three"})providers.push_back({
      {"id",id},{"edition","futari"},{"title","futari"},{"adapter","native"},{"data","content"},
      {"repository","demo/"+id},{"directory",id},{"builds",{{"windows-x64","player.exe"},{"linux-x64","player"}}},
      {"managedSaves",true},{"saveFormat",id=="three"?"save-v2":"save-v1"},
      {"community",true},{"playback",true},{"replayFormat","demo-v1"},{"protocol","native-v1"},{"leaderboard","demo"}});
    nativeRegistry=ReadRegistry(root,Catalogue(),doc.dump());
    const auto& one=nativeRegistry.providers.at(2);
    const auto& two=nativeRegistry.providers.at(3);
    const auto& three=nativeRegistry.providers.at(4);
    auto ini=Ini::Parse("[community]\nenabled=false\n[provider.two]\nsave_owner=one\n[provider.three]\nsave_owner=one\n");
    auto owner=ProviderSession(one,ini,root);
    auto session=ProviderSession(two,ini,root);
    Check(Json::parse(owner)["saveRoot"]==Json::parse(session)["saveRoot"],"shared saves");
    Check(Json::parse(ProviderSession(two,Ini::Parse(""),root))["saveRoot"]!=Json::parse(owner)["saveRoot"],"isolated saves");
    Reject([&]{ProviderSession(three,ini,root);});
    SetContext(session);
    auto save=FromUtf8(evac::Client::SaveRoot("save-v1"))/"slot.dat";
    Check(save==data/"provider-saves/futari/save-v1/one/slot.dat","save path");
    Check(evac_save_root_v1("save-v2",nullptr,0)==0 && evac_save_root_v1("save-v1",nullptr,0)>1,"C save API");
    const auto external=root/"external/SDOJ-Recomp/user_data/player.sav";
    const auto toml=root/"external/SDOJ-Recomp/saidaioujou_recomp_tu1.toml";
    const auto g2=root/"external/espgaluda2-recomp/user_data/slot.dat";
    const auto arcade=data/"esprade-arcade/default/esprade.eeprom";
    for(auto& file:{save,external,g2,arcade,toml})Write(file,"before");
    Reject([&]{backup::Destination(data,backup::ExternalSaves(root),backup::ExternalSettings(root),
                                 "external-settings/eandis.sdoj/bad.exe");});
    auto snapshot=backup::Create(root);
    for(auto& file:{save,external,g2,arcade,toml})Write(file,"after");
    auto previous=backup::Restore(root,snapshot);
    for(auto& file:{save,external,g2,arcade,toml})Check(Ini::ReadText(file)=="before","restore");
    Check(Ini::ReadText(previous/"external-saves/eandis.sdoj/player.sav")=="after","safety snapshot");
    Write(snapshot/"external-saves/eandis.sdoj/player.sav","bad");
    Reject([&]{backup::Restore(root,snapshot);});
    Check(Ini::ReadText(external)=="before","corrupt restore");
    auto dir=data/"replays/demo";
    std::string file="demo-v1-123.replay";
    Write(dir/file,"hello");
    Write(dir/(file+".json"),Json{{"game","demo"},{"format","demo-v1"},{"id","123"},{"size",5},
                                  {"sha256",Sha256(dir/file)}}.dump());
    auto callback=[](void*,const void* bytes,size_t n)->int{
      return std::string_view(static_cast<const char*>(bytes),n)=="hello"?1:0;
    };
    Check(evac_play_replay_v1("demo","demo-v1",callback,nullptr)==0,"normal startup");
    auto request=[&](std::string ticket) {
      fs::create_directory(dir/ticket);
      SetContext(ProviderSession(two,ini,root,"two:"+ticket+":"+file));
    };
    request("watch-1");
    Check(evac_play_replay_v1("demo","demo-v1",callback,nullptr)==1 && fs::exists(dir/"watch-1/accepted"),"offline playback");
    request("watch-2");
    Check(evac_play_replay_v1("demo","wrong",callback,nullptr)==-1 && fs::exists(dir/"watch-2/rejected"),"wrong format");
    request("watch-3");
    Write(dir/file,"other");
    Check(evac_play_replay_v1("demo","demo-v1",callback,nullptr)==-1,"changed file");
    Reject([&]{request("watch-4");});
    Reject([&]{ProviderSession(one,ini,root,"two:watch-4:"+file);});
    std::cout<<"Catalogue, managed saves, player backup, SDK playback passed\n";
    return 0;
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
