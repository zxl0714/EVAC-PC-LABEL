#include "community/http_client.h"

#include "community/curl_transfer.h"
#include <glib.h>
#include <memory>

namespace cave::community {
namespace {
constexpr std::size_t kTransferLimit = 12 * 1024 * 1024;

struct Reply {
  std::string text;
  bool overflow = false;
};

std::size_t Receive(char* data, std::size_t size, std::size_t count, void* context) noexcept {
  auto& reply = *static_cast<Reply*>(context);
  if (!size || count > (kTransferLimit - reply.text.size()) / size) {
    reply.overflow = true;
    return 0;
  }
  try {
    reply.text.append(data, size * count);
    return size * count;
  } catch (...) {
    return 0;
  }
}
}  // namespace

bool ValidEndpoint(std::string_view endpoint) {
  if (!InitializeCurl() || endpoint.empty() || endpoint.size() > 8192 ||
      endpoint.find('\0') != endpoint.npos || endpoint.find_first_of("\\ \t\r\n?#") != endpoint.npos)
    return false;
  std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> url(curl_url(), curl_url_cleanup);
  if (!url || curl_url_set(url.get(), CURLUPART_URL, std::string(endpoint).c_str(), CURLU_DISALLOW_USER))
    return false;
  auto part = [&](CURLUPart key) {
    char* value = nullptr;
    if (curl_url_get(url.get(), key, &value, 0) != CURLUE_OK) return std::string{};
    std::unique_ptr<char, decltype(&curl_free)> holder(value, curl_free);
    return std::string(value);
  };
  const auto scheme = part(CURLUPART_SCHEME);
  const auto host = part(CURLUPART_HOST);
  return !host.empty() && (scheme == "https" || (scheme == "http" &&
      (host == "127.0.0.1" || g_ascii_strcasecmp(host.c_str(), "localhost") == 0 || host == "[::1]")));
}

bool ValidNickname(std::string_view name) {
  if (name.empty() || name.size() > 48 || name.front() == ' ' || name.back() == ' ' ||
      !g_utf8_validate(name.data(), name.size(), nullptr)) return false;
  unsigned units = 0;
  for (const char* p = name.data(); p < name.data() + name.size(); p = g_utf8_next_char(p)) {
    const auto c = g_utf8_get_char(p);
    units += c > 0xffff ? 2 : 1;
    if (c < 0x20 || (c >= 0x7f && c <= 0x9f) || (c >= 0x200b && c <= 0x200f) ||
        (c >= 0x202a && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) || c == 0xfeff) return false;
  }
  return units <= 32;
}

HttpResult HttpClient::Perform(const Job& job) {
  if (job.path.empty() || job.path.size() > 8192 || job.path.front() != '/' ||
      job.path.starts_with("//") || job.path.find('\0') != job.path.npos ||
      job.path.find_first_of("\r\n#\\") != job.path.npos) return {0, kHttpInvalidParameter, {}};
  const auto payload = job.body.is_null() ? std::string{} : job.body.dump();
  if (payload.size() > kTransferLimit) return {0, kHttpFileTooLarge, {}};
  std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> easy(curl_easy_init(), curl_easy_cleanup);
  std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(
      curl_slist_append(nullptr, "Content-Type: application/json"), curl_slist_free_all);
  if (!easy || !headers) throw std::bad_alloc();
  const auto url = endpoint_ + job.path;
  Reply reply;
  auto option = [&](CURLoption key, auto value) {
    if (curl_easy_setopt(easy.get(), key, value) != CURLE_OK)
      throw std::runtime_error("Cannot configure community HTTP request");
  };
  option(CURLOPT_URL, url.c_str());
  option(CURLOPT_USERAGENT, "CaveCommunity/1");
  option(CURLOPT_NOSIGNAL, 1L);
  option(CURLOPT_CONNECTTIMEOUT_MS, 2000L);
  option(CURLOPT_TIMEOUT_MS, 8000L);
  option(CURLOPT_HTTPHEADER, headers.get());
  option(CURLOPT_WRITEFUNCTION, &Receive);
  option(CURLOPT_WRITEDATA, &reply);
  if (!job.body.is_null()) {
    option(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload.size()));
    option(CURLOPT_POSTFIELDS, payload.data());
  }
  const auto code = PerformCurlTransfer(easy.get(), stopping_);
  long status = 0;
  curl_easy_getinfo(easy.get(), CURLINFO_RESPONSE_CODE, &status);
  HttpResult result;
  result.status = static_cast<unsigned>(status);
  if (stopping_) result.error = kHttpCancelled;
  else if (reply.overflow) result.error = kHttpBufferOverflow;
  else if (code != CURLE_OK) result.error = 12000u + static_cast<unsigned>(code);
  else {
    result.body = nlohmann::json::parse(reply.text, nullptr, false);
    if (!result.body.is_object()) result.error = kHttpInvalidData;
  }
  return result;
}
}  // namespace cave::community
