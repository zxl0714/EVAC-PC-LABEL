#pragma once
#include <atomic>
#include <cstddef>
#include <map>
#include <string>
#include <vector>
#include <curl/curl.h>

namespace kt::community {
struct CurlResponse {
    unsigned status{};
    CURLcode error{};
    bool invalid{};
    std::map<std::string, std::wstring> headers;
    std::vector<std::byte> bytes;
};
CurlResponse GetCurlResponse(const std::string& url, const std::string* payload, bool replay,
                             bool secure, const std::atomic<bool>& stopping);
}
