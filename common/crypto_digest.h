#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <glib.h>
#endif

namespace cave {
class Digest {
  static void Need(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
public:
  Digest(const Digest&) = delete;
  Digest& operator=(const Digest&) = delete;
#ifdef _WIN32
  static constexpr auto Sha1 = BCRYPT_SHA1_ALGORITHM;
  static constexpr auto Sha256 = BCRYPT_SHA256_ALGORITHM;
  BCRYPT_ALG_HANDLE algorithm{};
  BCRYPT_HASH_HANDLE hash{};
  explicit Digest(const wchar_t* name) {
    Need(BCryptOpenAlgorithmProvider(&algorithm,name,nullptr,0)>=0,"Cannot initialize digest");
    if(BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,BCRYPT_HASH_REUSABLE_FLAG)<0) {
      BCryptCloseAlgorithmProvider(algorithm,0);algorithm=nullptr;
      throw std::runtime_error("Cannot initialize reusable digest");
    }
  }
  ~Digest(){if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);}
  void Add(const uint8_t* data,uint32_t size) {
    Need(BCryptHashData(hash,const_cast<PUCHAR>(data),size,0)>=0,"Digest failed");
  }
  template<size_t N> std::array<uint8_t,N> Finish() {
    std::array<uint8_t,N> value{};
    Need(BCryptFinishHash(hash,value.data(),ULONG(N),0)>=0,"Digest finish failed");return value;
  }
#else
  static constexpr auto Sha1 = G_CHECKSUM_SHA1;
  static constexpr auto Sha256 = G_CHECKSUM_SHA256;
  std::unique_ptr<GChecksum, decltype(&g_checksum_free)> hash;
  explicit Digest(GChecksumType algorithm) : hash(g_checksum_new(algorithm), g_checksum_free) {
    Need(bool(hash), "Cannot initialize digest");
  }
  void Add(const uint8_t* data, uint32_t size) { g_checksum_update(hash.get(), data, size); }
  template<size_t N> std::array<uint8_t,N> Finish() {
    std::array<uint8_t,N> result{};
    gsize size = N;
    g_checksum_get_digest(hash.get(), result.data(), &size);
    Need(size == N, "Unexpected digest length");
    g_checksum_reset(hash.get());
    return result;
  }
#endif
};
}
