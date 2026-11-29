#include "curl_transfer.h"
#include <memory>
#include <stdexcept>

namespace cave::community {
namespace {
struct CurlRuntime {
  CURLcode status = curl_global_init(CURL_GLOBAL_DEFAULT);
  ~CurlRuntime() { if (status == CURLE_OK) curl_global_cleanup(); }
};
}
bool InitializeCurl() {
  static const CurlRuntime runtime;
  return runtime.status == CURLE_OK;
}
CURLcode PerformCurlTransfer(CURL* easy, const std::atomic<bool>& stopping) {
  std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> multi(curl_multi_init(), curl_multi_cleanup);
  if (!multi) throw std::bad_alloc();
  if (curl_multi_add_handle(multi.get(), easy) != CURLM_OK)
    throw std::runtime_error("Cannot start community HTTP request");
  int active = 0;
  auto transfer = curl_multi_perform(multi.get(), &active);
  // Bound shutdown latency even if the server sends no bytes.
  while (active && transfer == CURLM_OK && !stopping) {
    transfer = curl_multi_poll(multi.get(), nullptr, 0, 100, nullptr);
    if (transfer == CURLM_OK) transfer = curl_multi_perform(multi.get(), &active);
  }
  int remaining = 0;
  const auto* message = curl_multi_info_read(multi.get(), &remaining);
  const auto code = message && message->msg == CURLMSG_DONE ? message->data.result : CURLE_RECV_ERROR;
  curl_multi_remove_handle(multi.get(), easy);
  return code;
}
}
