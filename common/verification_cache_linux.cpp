#include "common/verification_cache.h"
#include "backends/ps2/disc_image.h"

namespace cave {
// Linux currently revalidates the contents, including logical CD sectors for CHD.
VerificationCache::VerificationCache(const fs::path&) {}
VerificationCache::~VerificationCache() = default;
void VerificationCache::Flush() noexcept {}
std::string VerificationCache::Digest(const fs::path& file) {
    return DigestRange(file,0,fs::file_size(file));
}
std::string VerificationCache::DigestRange(const fs::path& file,uint64_t offset,uint64_t bytes,bool logical_disc) {
    ++reads;
    bytes_read+=bytes;
    if (!logical_disc) return Sha256Range(file,offset,bytes);
    ps2::DiscImage image(file);
    return Sha256Range(image,image.Size(),offset,bytes);
}
std::string FileDigest(const fs::path& file,VerificationCache* cache) {
    return cache?cache->Digest(file):Sha256(file);
}
std::string FileDigestRange(const fs::path& file,uint64_t offset,uint64_t bytes,VerificationCache* cache) {
    return cache?cache->DigestRange(file,offset,bytes):Sha256Range(file,offset,bytes);
}
}
