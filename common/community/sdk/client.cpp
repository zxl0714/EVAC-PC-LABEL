#include "client.h"
#include "profiles_generated.h"
#include "evac.h"
#include "transport.h"
#include "community/replay_encoding.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <stdexcept>

namespace evac {
using namespace cave::community;
namespace {
const Json& Profiles() {
  static const Json profiles=Json::parse(defaultProfiles);
  return profiles;
}
void Require(bool valid){if(!valid)throw std::runtime_error("Invalid community request or response");}
constexpr size_t maxJson=12*1024*1024;
Json Fetch(std::string url,const Json& post=nullptr) {
  auto result=Json::parse(Request(std::move(url),maxJson,post.is_null()?std::string{}:post.dump()).body);
  Require(result.is_object());
  return result;
}
}
bool Client::Supported(std::string_view id) {
  return Profiles().contains(std::string(id));
}
std::string Client::ReplayFormat(std::string_view id) {
  return Profiles().at(std::string(id)).at("format").get<std::string>();
}
bool Client::Accepts(std::string_view format) const {
  return format==format_ || (!alternate_.empty() && format==alternate_);
}
Client::Client(std::string endpoint,std::string game,std::string protocol,std::string format):game_(std::move(game)) {
  auto token=[](const std::string& s) {
    return !s.empty() && s.size()<=100 && s.front()!='.' && s.back()!='.' &&
      s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")==s.npos;
  };
  Require(token(game_) && endpoint.find('?')==std::string::npos);
  if(Supported(game_)) {
    auto& profile=Profiles().at(game_);
    format_=ReplayFormat(game_);
    alternate_=profile.value("alternate","");
    const auto preset=profile.at("protocol").get<std::string>();
    Require((protocol.empty() || protocol==preset) && (format.empty() || Accepts(format)));
    protocol=preset;
  } else {
    Require(token(format) && (protocol=="native-v1" || protocol=="ps4-v1" || protocol=="xstorage-v1"));
    format_=std::move(format);
  }
  ps4_=protocol=="ps4-v1";
  storage_=protocol=="xstorage-v1";
  while(endpoint.ends_with('/'))endpoint.pop_back();
  base_=endpoint+"/games/"+game_;
}
static Json LaunchContext() {
  const char* value=std::getenv("EVAC_COMMUNITY_V1");
  return value && *value?Json::parse(value):Json::object();
}
std::string Client::SaveRoot(std::string_view format) {
  const auto ctx=LaunchContext();
  if(format.empty() || ctx.value("saveFormat","")!=format)return {};
  return ctx.value("saveRoot","");
}
int Client::PlayRequested(std::string_view game,std::string_view format,
                          const std::function<bool(std::span<const uint8_t>)>& play) {
  namespace fs=std::filesystem;
  fs::path reply;
  bool accepted=false;
  try {
    auto ctx=LaunchContext();
    if(!ctx.contains("playback"))return 0;
    const auto& p=ctx.at("playback");
    const auto path=fs::u8path(p.at("path").get<std::string>());
    const auto dir=fs::u8path(p.at("reply").get<std::string>());
    Require(path.is_absolute() && path.extension()==".replay" && dir.parent_path()==path.parent_path() &&
            dir.filename().string().starts_with("watch-") && !fs::is_symlink(dir) &&
            fs::is_directory(dir) && fs::is_empty(dir));
    reply=dir;
    Require(!format.empty() && !game.empty() && p.at("game").get<std::string>()==game && p.at("format").get<std::string>()==format &&
            fs::is_regular_file(path) && !fs::is_symlink(path));
    const auto n=fs::file_size(path);
    Require(n>0 && n<=kReplayEncodingLimit && n==p.at("size"));
    std::vector<uint8_t> data(static_cast<size_t>(n));
    std::ifstream file(path,std::ios::binary);
    Require(bool(file.read(reinterpret_cast<char*>(data.data()),data.size())) &&
            file.peek()==std::char_traits<char>::eof() && ReplaySha256(data)==p.at("sha256").get<std::string>());
    accepted=play(data);
  }catch(...){accepted=false;}
  if(!reply.empty()) {
    std::error_code ec;
    fs::create_directory(reply/(accepted?"accepted":"rejected"),ec);
  }
  return accepted?1:-1;
}
Json Client::LauncherSettings() {
  auto config=LaunchContext();
  if(!config.value("enabled",false))return {{"enabled",false}};
  Require(config.at("nickname").is_string() && config.at("endpoint").is_string() && config.at("game").is_string());
  return config;
}
Client Client::FromLauncher() {
  auto config=LauncherSettings();
  if(!config.at("enabled").get<bool>())throw std::runtime_error("Community disabled");
  return Client(config.at("endpoint").get<std::string>(),config.at("game").get<std::string>(),
                config.value("protocol",""),config.value("replayFormat",""));
}
Json Client::Boards() const {
  auto list=Fetch(base_+"/boards").at("boards");
  Require(list.is_array() && list.size()<=1024);
  for(auto& item:list) {
    Require(item.at(ps4_?"id":"view").is_number_integer());
    if(!ps4_)Require(item.at("rules").is_string());
  }
  return list;
}
Json Client::Leaderboard(int board,std::string rules,int start,int count) const {
  Require(board>=0 && start>=1 && start<=1000000 && count>0 && count<=100);
  Require(!rules.empty() && rules.size()<=96 &&
          rules.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_")==rules.npos);
  auto page=Fetch(base_+(ps4_?"/leaderboards?board=":"/leaderboard?view=")+std::to_string(board)+
                  "&rules="+rules+"&start="+std::to_string(start)+"&count="+std::to_string(count));
  Require(page.at(ps4_?"board":"view")==board && page.at("rules")==rules && page.at("start")==start &&
          page.at("total").is_number_unsigned());
  auto& rows=page.at(ps4_?"entries":"rows");
  Require(rows.is_array() && rows.size()<=size_t(count));
  for(auto& row:rows) {
    Require(row.at("nickname").is_string() && row.at("rank").is_number_unsigned() && row.at("score").is_string());
    const auto& score=row.at("score").get_ref<const std::string&>();
    Require(!score.empty() && score.size()<=20 && score.find_first_not_of("0123456789")==score.npos);
  }
  return page;
}
Json Client::SubmitScore(Json score) const {
  Require(score.is_object() && score.contains(ps4_?"board":"view"));
  if(!ps4_)score["protocol"]=1;
  return Fetch(base_+"/scores",score);
}
Json Client::UploadReplay(Json metadata,std::span<const uint8_t> bytes) const {
  Require(metadata.is_object() && Accepts(metadata.at("format").get<std::string>()));
  if(!ps4_)metadata["protocol"]=1;
  metadata["sha256"]=ReplaySha256(bytes);
  metadata[ps4_?"payload_base64":storage_?"payload":"data"]=ReplayBase64(bytes);
  return Fetch(base_+"/replays",metadata);
}
std::vector<uint8_t> Client::DownloadReplay(const Json& row) const {
  const auto id=row.at(ps4_?"entry_id":"replay_id").get<std::string>();
  Require(id.size()==32 && id.find_first_not_of("0123456789abcdef")==id.npos);
  const auto& ref=ps4_?row.at("replay"):row;
  auto format=ref.at(ps4_?"format":"replay_format").get<std::string>();
  auto size=ref.at(ps4_?"size":"replay_size").get<size_t>();
  Require(Accepts(format) && size && size<=kReplayEncodingLimit);
  auto hash=ps4_?ref.at("sha256").get<std::string>():ref.value("replay_sha256","");
  if(ps4_) {
    auto reply=Request(base_+"/entries/"+id+"/replay",size);
    Require(reply.format==format && reply.sha256==hash && reply.body.size()==size);
    std::vector<uint8_t> data(reply.body.begin(),reply.body.end());
    Require(ReplaySha256(data)==hash);
    return data;
  }
  const auto replay=Fetch(base_+"/replays/"+id);
  Require(replay.at("id")==id && replay.at("format")==format && replay.at(storage_?"size":"bytes")==size);
  if(storage_)Require(replay.at("score_id")==row.at("id"));
  auto data=ReplayUnbase64(replay.at(storage_?"payload":"data").get<std::string>());
  Require(data.size()==size && replay.at("sha256")==ReplaySha256(data) &&
          (hash.empty()?storage_:replay.at("sha256")==hash));
  return data;
}
}

extern "C" void evac_community_v1(const char* endpoint,const char* game,const char* operation,
                                  const char* json,const void* replay,size_t size,
                                  evac_result_fn complete,void* context) {
  if(!complete)return;
  try {
    if(!operation || (size && !replay) || bool(endpoint)!=bool(game))throw std::invalid_argument("Invalid argument");
    const std::string_view op(operation);
    if(op=="settings") {
      auto state=evac::Client::LauncherSettings().dump();
      complete(context,0,state.data(),state.size());
      return;
    }
    auto args=evac::Json::parse(json?json:"{}");
    auto profile=args.value("_evac",evac::Json::object());
    args.erase("_evac");
    auto api=endpoint?evac::Client(endpoint,game,profile.value("protocol",""),profile.value("replayFormat","")):
                      evac::Client::FromLauncher();
    evac::Json result;
    if(op=="boards")result=api.Boards();
    else if(op=="leaderboard")result=api.Leaderboard(args.at("board").get<int>(),args.value("rules","standard"),
                                                     args.value("start",1),args.value("count",20));
    else if(op=="score")result=api.SubmitScore(args);
    else if(op=="upload")result=api.UploadReplay(args,{static_cast<const uint8_t*>(replay),size});
    else if(op=="download") {
      auto data=api.DownloadReplay(args);
      complete(context,0,data.data(),data.size());
      return;
    } else throw std::invalid_argument("Unknown operation");
    auto body=result.dump();
    complete(context,0,body.data(),body.size());
  }catch(const std::exception& error){complete(context,1,error.what(),std::strlen(error.what()));}
}

extern "C" size_t evac_save_root_v1(const char* format,char* path,size_t capacity) {
  try {
    if(!format)return 0;
    const auto root=evac::Client::SaveRoot(format);
    if(root.empty())return 0;
    if(path && capacity>root.size())std::memcpy(path,root.c_str(),root.size()+1);
    return root.size()+1;
  }catch(...){return 0;}
}
extern "C" int evac_play_replay_v1(const char* game,const char* format,evac_player_fn player,void* context) {
  try {
    if(!game || !format || !player)return -1;
    return evac::Client::PlayRequested(game,format,[&](std::span<const uint8_t> bytes){
      return player(context,bytes.data(),bytes.size())==1;
    });
  }catch(...){return -1;}
}
