#pragma once
#include <string>
#include <string_view>
namespace evac {
struct Response {
  std::string body, sha256, format;
};
Response Request(std::string url, size_t limit, std::string_view post={});
}
