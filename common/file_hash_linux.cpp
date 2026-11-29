#include "common/verification_cache.h"
#include <glib.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace cave {
std::string Sha256Range(std::istream& input,uint64_t size,uint64_t offset,uint64_t bytes) {
    if(offset>size || bytes>size-offset) throw std::runtime_error("Invalid SHA-256 range");
    input.clear();
    input.seekg(static_cast<std::streamoff>(offset));
    if(!input) throw std::runtime_error("Cannot seek for SHA-256");
    std::unique_ptr<GChecksum,decltype(&g_checksum_free)> checksum(g_checksum_new(G_CHECKSUM_SHA256),g_checksum_free);
    if(!checksum) throw std::bad_alloc();
    std::array<char,65536> buffer;
    while(bytes) {
        const auto count=std::min<uint64_t>(bytes,buffer.size());
        if(!input.read(buffer.data(),static_cast<std::streamsize>(count))) throw std::runtime_error("Cannot read SHA-256 range");
        g_checksum_update(checksum.get(),reinterpret_cast<const guchar*>(buffer.data()),count);
        bytes-=count;
    }
    return g_checksum_get_string(checksum.get());
}
std::string Sha256Range(const fs::path& path,uint64_t offset,uint64_t bytes) {
    std::ifstream input(path,std::ios::binary);
    if(!input) throw std::runtime_error("Cannot open "+Utf8(path));
    return Sha256Range(input,fs::file_size(path),offset,bytes);
}
std::string Sha256(const fs::path& path) { return Sha256Range(path,0,fs::file_size(path)); }
}  // namespace cave
