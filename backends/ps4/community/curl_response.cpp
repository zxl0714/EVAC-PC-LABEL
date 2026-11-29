#include "curl_response.h"
#include "protocol.h"
#include "common/community/curl_transfer.h"
#include <algorithm>
#include <memory>
#include <stdexcept>

namespace kt::community {
namespace {
char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }
struct Transfer {
    CURL* easy{};
    bool replay{};
    CurlResponse reply;
};
std::size_t Header(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto& reply = static_cast<Transfer*>(context)->reply;
    if (size != 1) { reply.invalid = true; return 0; }
    try {
        std::string_view line(data, count);
        if (line.starts_with("HTTP/")) { reply.headers.clear(); return count; }
        const auto colon = line.find(':');
        if (colon == line.npos || colon > 20) return count;
        std::string name(line.substr(0, colon));
        std::transform(name.begin(), name.end(), name.begin(), Lower);
        if (name != "content-type" && name != "content-length" && name != "content-encoding" &&
            name != "x-replay-format" && name != "x-replay-sha256") return count;
        auto value = line.substr(colon + 1);
        const auto first = value.find_first_not_of(" \t\r\n");
        value = first == value.npos ? std::string_view{} : value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
        if (value.size() > 2048 || reply.headers.contains(name)) { reply.invalid = true; return 0; }
        std::wstring normalized;
        for (unsigned char c : value) {
            if (c < 32 || c > 126) { reply.invalid = true; return 0; }
            normalized.push_back(Lower(static_cast<char>(c)));
        }
        reply.headers.emplace(std::move(name), std::move(normalized));
        return count;
    } catch (...) { reply.invalid = true; return 0; }
}
std::size_t Body(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto& transfer = *static_cast<Transfer*>(context);
    long status{};
    curl_easy_getinfo(transfer.easy, CURLINFO_RESPONSE_CODE, &status);
    auto& reply = transfer.reply;
    const auto limit = transfer.replay && status == 200 ? kReplayLimit : kJsonReplyLimit;
    if (size != 1 || reply.bytes.size() > limit || count > limit - reply.bytes.size()) { reply.invalid = true; return 0; }
    try {
        const auto* begin = reinterpret_cast<const std::byte*>(data);
        reply.bytes.insert(reply.bytes.end(), begin, begin + count);
        return count;
    } catch (...) { reply.invalid = true; return 0; }
}
}
CurlResponse GetCurlResponse(const std::string& url, const std::string* payload, bool replay,
                             bool secure, const std::atomic<bool>& stopping) {
    if (!cave::community::InitializeCurl()) throw std::runtime_error("Cannot initialize libcurl");
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> request(curl_easy_init(), curl_easy_cleanup);
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(
        curl_slist_append(nullptr, "Content-Type: application/json"), curl_slist_free_all);
    if (!request || !headers) throw std::bad_alloc();
    Transfer transfer{request.get(), replay, {}};
    const auto option = [&](CURLoption key, auto value) {
        if (curl_easy_setopt(request.get(), key, value) != CURLE_OK) throw std::runtime_error("Cannot configure community request");
    };
    option(CURLOPT_URL, url.c_str());
    option(CURLOPT_USERAGENT, "EVAC-PC-LABEL");
    option(CURLOPT_NOSIGNAL, 1L);
    option(CURLOPT_CONNECTTIMEOUT_MS, 2000L);
    option(CURLOPT_TIMEOUT_MS, 8000L);
    if (!secure) option(CURLOPT_NOPROXY, "*");
    option(CURLOPT_FOLLOWLOCATION, 0L);
    option(CURLOPT_HTTPHEADER, headers.get());
    option(CURLOPT_HEADERFUNCTION, &Header);
    option(CURLOPT_HEADERDATA, &transfer);
    option(CURLOPT_WRITEFUNCTION, &Body);
    option(CURLOPT_WRITEDATA, &transfer);
    if (payload) {
        option(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload->size()));
        option(CURLOPT_POSTFIELDS, payload->data());
    }
    transfer.reply.error = cave::community::PerformCurlTransfer(request.get(), stopping);
    long status{};
    curl_easy_getinfo(request.get(), CURLINFO_RESPONSE_CODE, &status);
    transfer.reply.status = static_cast<unsigned>(status);
    return std::move(transfer.reply);
}
}
