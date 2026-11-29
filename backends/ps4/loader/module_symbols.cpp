#include "module_symbols.h"
#include "../content/content_view.h"
#include "common/crypto_digest.h"
#include <cstring>

namespace cave::ps4 {
bool ModulePath(const char* text, std::string& name) {
    if (!text || strnlen(text, 4097) > 4096) { return false; }
    const std::string_view path(text);
    if (!path.starts_with("/app0/")) { return false; }
    const auto base = path.substr(6);
    if (base.empty() || base.size() > 240 || base == "." || base == ".." ||
        base.find_first_of("/\\:") != std::string_view::npos || !base.ends_with(".prx")) { return false; }
    for (auto c : base) { if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) >= 127 || c == '<' || c == '>' || c == '?' || c == '*' || c == '"') { return false; } }
    name.assign(base);
    return true;
}
std::string SymbolNid(std::string_view name) {
    constexpr std::array<unsigned char, 16> salt{0x51, 0x8d, 0x64, 0xa6, 0x35, 0xde, 0xd8, 0xc1, 0xe6, 0xb0, 0x39, 0xb1, 0xc3, 0xe5, 0x52, 0x30};
    if (name.size() > 4096) throw std::runtime_error("Oversized module symbol");
    cave::Digest hash(cave::Digest::Sha1);
    hash.Add(reinterpret_cast<const std::uint8_t*>(name.data()), static_cast<std::uint32_t>(name.size()));
    hash.Add(salt.data(), static_cast<std::uint32_t>(salt.size()));
    const auto digest = hash.Finish<20>();
    std::uint64_t value{};
    for (unsigned i = 0; i < 8; ++i) { value |= static_cast<std::uint64_t>(digest[i]) << (8 * i); }
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-";
    std::string result;
    for (int shift = 58; shift >= 4; shift -= 6) { result += alphabet[(value >> shift) & 63]; }
    result += alphabet[(value & 15) << 2];
    return result;
}
void VerifyModuleDigest(kt::content::ReadOnlyFile& source, const std::array<std::uint8_t, 32>& expected) {
    cave::Digest hash(cave::Digest::Sha256);
    std::array<std::byte, 64 * 1024> buffer;
    for (std::uint64_t offset = 0; offset < source.Size();) {
        const auto read = source.ReadAt(offset, buffer);
        if (!read) throw std::runtime_error("Cannot hash selected module source");
        hash.Add(reinterpret_cast<const std::uint8_t*>(buffer.data()), static_cast<std::uint32_t>(read));
        offset += read;
    }
    if (hash.Finish<32>() != expected)
        throw std::runtime_error("Prepared module differs from the patch-first content view; prepare the selected original module");
}
std::span<const char* const> LinkedOriginalModules(const std::array<std::uint8_t,32>& contract) {
    constexpr std::array<std::uint8_t,32> garegga{
        0x4c,0xc8,0x96,0x22,0x3d,0x6a,0x5d,0x85,0x29,0x78,0xbe,0x63,0x91,0x61,0x42,0xb7,
        0x02,0x21,0x34,0xe9,0xb0,0xb4,0x8c,0x4d,0x85,0xa6,0x65,0x13,0xd5,0x0b,0xc9,0x84};
    constexpr std::array<std::uint8_t,32> garegga_jp{
        0xbb,0x5a,0xd8,0x51,0x43,0x23,0x4a,0x13,0xd5,0x3a,0xee,0xce,0x58,0xad,0x92,0x2b,
        0xde,0xea,0xaf,0x70,0x29,0x5c,0x75,0xae,0xbd,0x17,0xf6,0xde,0xb2,0x58,0x59,0x29};
    if (contract != garegga && contract != garegga_jp) return {};
    // Battle Garegga links these six original PRXs in DT_NEEDED. Unlike
    // later titles it does not load them via sceKernelLoadStartModule.
    // Integration is their only game-module dependency, so start it first.
    static constexpr const char* linked[]{"emu_integration.prx","garegga_01000.prx",
        "garegga_01010.prx","garegga_01020.prx","garegga_01030.prx","garegga_01040.prx"};
    return linked;
}
}
