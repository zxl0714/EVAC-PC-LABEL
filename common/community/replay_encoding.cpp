// Shared lossless replay transport encoding, factored from the maintained G2 adapter.
#include "community/replay_encoding.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#else
#include <glib.h>
#include <cerrno>
#include <sys/random.h>
#include <memory>
#endif
#include <stdexcept>
namespace cave::community {
namespace {void Check(bool ok){if(!ok)throw std::runtime_error("Invalid replay encoding");}}
void SecureRandomBytes(std::span<uint8_t> bytes) {
#ifdef _WIN32
  if(bytes.size()>UINT32_MAX || BCryptGenRandom(nullptr,bytes.data(),static_cast<ULONG>(bytes.size()),
       BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("Random source unavailable");
#else
  while(!bytes.empty()) {
    const auto count=getrandom(bytes.data(),bytes.size(),0);
    if(count<0 && errno==EINTR)continue;
    if(count<=0)throw std::runtime_error("Random source unavailable");
    bytes=bytes.subspan(static_cast<size_t>(count));
  }
#endif
}
std::string ReplaySha256(std::span<const uint8_t> record) {
  Check(!record.empty() && record.size()<=kReplayEncodingLimit);
#ifdef _WIN32
  uint8_t hash[32];
  Check(BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,const_cast<PUCHAR>(record.data()),ULONG(record.size()),hash,32)>=0);
  constexpr char hex[]="0123456789abcdef";
  std::string result;
  for(auto byte:hash) { result+=hex[byte>>4]; result+=hex[byte&15]; }
  return result;
#else
  std::unique_ptr<char,decltype(&g_free)> digest(
      g_compute_checksum_for_data(G_CHECKSUM_SHA256,record.data(),record.size()),g_free);
  Check(bool(digest));
  return digest.get();
#endif
}
std::string ReplayBase64(std::span<const uint8_t> record) {
  Check(!record.empty() && record.size()<=kReplayEncodingLimit);
#ifdef _WIN32
  DWORD count=0;
  constexpr DWORD flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
  Check(CryptBinaryToStringA(record.data(),DWORD(record.size()),flags,nullptr,&count));
  std::string result(count,'\0');
  Check(CryptBinaryToStringA(record.data(),DWORD(record.size()),flags,result.data(),&count));
  result.resize(count);
  while(!result.empty() && result.back()=='\0')result.pop_back();
  return result;
#else
  std::unique_ptr<char,decltype(&g_free)> encoded(g_base64_encode(record.data(),record.size()),g_free);
  Check(bool(encoded));
  return encoded.get();
#endif
}
std::vector<uint8_t> ReplayUnbase64(const std::string& text) {
  Check(!text.empty() && text.size()<=(kReplayEncodingLimit+2)/3*4 && text.size()%4==0 &&
      text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=")==text.npos);
#ifdef _WIN32
  DWORD count=0;
  constexpr DWORD flags=CRYPT_STRING_BASE64|CRYPT_STRING_STRICT;
  Check(CryptStringToBinaryA(text.data(),DWORD(text.size()),flags,nullptr,&count,nullptr,nullptr));
  Check(count>0 && count<=kReplayEncodingLimit);
  std::vector<uint8_t> result(count);
  Check(CryptStringToBinaryA(text.data(),DWORD(text.size()),flags,result.data(),&count,nullptr,nullptr));
  result.resize(count);
#else
  gsize count=0;
  std::unique_ptr<guchar,decltype(&g_free)> decoded(g_base64_decode(text.c_str(),&count),g_free);
  Check(decoded && count && count<=kReplayEncodingLimit);
  std::vector<uint8_t> result(decoded.get(),decoded.get()+count);
#endif
  Check(ReplayBase64(result)==text);
  return result;
}
}
