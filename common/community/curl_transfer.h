#pragma once
#include <atomic>
#include <curl/curl.h>

namespace cave::community {
bool InitializeCurl();
// Poll in short intervals so shutdown can cancel a transfer even before the server responds.
CURLcode PerformCurlTransfer(CURL* request, const std::atomic<bool>& stopping);
}
