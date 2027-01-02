#pragma once
#include <nlohmann/json.hpp>
#include <span>
#include <functional>
#include <string>
#include <vector>

namespace evac {
using Json=nlohmann::json;
// Calls block; run them on a worker. Clients hold no game state or credentials.
class Client {
 public:
  Client(std::string endpoint,std::string game,std::string protocol={},std::string format={});
  static Json LauncherSettings();
  static std::string SaveRoot(std::string_view format);
  static int PlayRequested(std::string_view game,std::string_view format,
                           const std::function<bool(std::span<const uint8_t>)>& play);
  static Client FromLauncher();
  Json Boards() const;
  Json Leaderboard(int board,std::string rules="standard",int start=1,int count=20) const;
  Json SubmitScore(Json score) const;
  Json UploadReplay(Json receipt,std::span<const uint8_t> bytes) const;
  std::vector<uint8_t> DownloadReplay(const Json& row) const;
  static bool Supported(std::string_view game);
  static std::string ReplayFormat(std::string_view game);
 private:
  std::string base_,game_,format_,alternate_;
  bool storage_{};
  bool Accepts(std::string_view format) const;
  bool ps4_{};
};
}
