#pragma once
#include "common/settings.h"
#include "common/paths.h"
#include <nlohmann/json.hpp>
#include <atomic>
#include <chrono>
#include <fstream>
#include <functional>
#include <thread>

namespace cave::launcher::reports {
using Json = nlohmann::json;
using UploadProgress = std::function<void(uint64_t,uint64_t)>;
struct RequestError:std::runtime_error {
  RequestError(std::string message,bool canRetry):std::runtime_error(std::move(message)),retryable(canRetry){}
  bool retryable;
};

inline std::string Receipt(const Json& response) {
  const auto id=response.at("id").get<std::string>();
  if(id.empty() || id.size()>80 || id.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz-")!=std::string::npos)
    throw std::runtime_error("Invalid report ID");
  return id;
}

// Each upload keeps its token and the last acknowledged byte offset across retries.
struct FileTransfer {
  fs::path file;
  fs::file_time_type modified;
  uint64_t bytes{}, sent{}, partSize{};
  std::string metadata;
  FileTransfer(const fs::path& path, std::string_view game, std::string_view note, std::string_view version)
      : file(path), modified(fs::last_write_time(path)), bytes(fs::file_size(path)) {
    if(!fs::is_regular_file(path) || !bytes || bytes>16ull*1024*1024*1024)
      throw std::runtime_error("Select a file between 1 byte and 16 GiB");
    if(note.size()>8000 || !ValidUtf8(note))throw std::runtime_error("Message is too long");
    metadata=Json{{"game",game},{"version",version},{"name",Utf8(file.filename())},{"message",note},{"bytes",bytes}}.dump();
  }

  template<class Send>
  std::string Run(const std::atomic_bool& cancel,const UploadProgress& progress,Send send) {
    const auto request=[&](const char* method,std::string suffix,const char* type,std::string_view body,unsigned status) -> Json {
      for(unsigned attempt=0;;++attempt) {
        if(cancel.load())return Json{};
        try {return send(method,suffix,type,body,status);}
        catch(const RequestError& error) {
          if(cancel.load())return Json{};
          if(!error.retryable || attempt==2)throw;
          std::this_thread::sleep_for(std::chrono::milliseconds(500*(attempt+1)));
        }
      }
    };
    const auto finishCancelled=[&] {
      try {send("DELETE","","",{},200);}catch(const std::exception&){}
      return std::string{};
    };
    if(fs::file_size(file)!=bytes || fs::last_write_time(file)!=modified)throw std::runtime_error("The selected file changed. Select it again.");
    std::ifstream input(file,std::ios::binary);
    if(!input)throw std::runtime_error("Cannot read the selected file");
    if(!partSize) {
      const Json reply=request("POST","","application/json",metadata,200);
      if(cancel.load())return finishCancelled();
      const auto requested=reply.at("part_size").get<uint64_t>();
      if(requested<1024*1024 || requested>32*1024*1024)throw std::runtime_error("Invalid upload part size");
      partSize=requested;
    }
    input.seekg(std::streamoff(sent));
    std::string body(static_cast<size_t>(partSize),'\0');
    progress(sent,bytes);
    while(sent<bytes && !cancel.load()) {
      const auto read=static_cast<size_t>((std::min)(partSize,bytes-sent));
      if(!input.read(body.data(),static_cast<std::streamsize>(read)))throw std::runtime_error("Cannot read the selected file");
      const auto part=sent/partSize+1;
      const Json reply=request("PUT","/"+std::to_string(part),"application/octet-stream",std::string_view(body).substr(0,read),200);
      if(cancel.load())break;
      if(reply.at("part").get<uint64_t>()!=part)throw std::runtime_error("Invalid upload part receipt");
      sent+=read;
      progress(sent,bytes);
    }
    if(cancel.load())return finishCancelled();
    const Json reply=request("POST","/complete","",{},201);
    if(cancel.load() && reply.is_null())return finishCancelled();
    return Receipt(reply);
  }
};
}
