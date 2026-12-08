#pragma once
#include "image_memory.h"
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace cave::ps4 {
class Reader {
public:
    explicit Reader(const std::filesystem::path& path) : stream_(path, std::ios::binary) {
        if (!stream_ || std::filesystem::file_size(path) > kMaximumImageBytes) {
            throw std::runtime_error("Missing or oversized native probe input");
        }
    }

    void Read(void* target, std::size_t size) {
        if (size > kMaximumImageBytes || !stream_.read(static_cast<char*>(target), static_cast<std::streamsize>(size))) {
            throw std::runtime_error("Truncated native probe input");
        }
    }

    template <typename T>
    T Value() {
        T result{};
        Read(&result, sizeof(result));
        return result;
    }

    std::string String() {
        const auto size = Value<std::uint32_t>();
        if (size > 4096) {
            throw std::runtime_error("Oversized import name");
        }
        std::string result(size, '\0');
        Read(result.data(), size);
        if (result.find('\0') != std::string::npos) {
            throw std::runtime_error("Embedded NUL in import name");
        }
        return result;
    }

    void End() {
        if (stream_.peek() != std::char_traits<char>::eof()) {
            throw std::runtime_error("Trailing native probe input data");
        }
    }

private:
    std::ifstream stream_;
};

struct Header {
    std::array<char, 8> magic;
    std::uint64_t image_size, entry, segments, relocations, imports, procparam, capabilities;
    std::array<std::uint8_t, 32> source_sha256;
    bool operator==(const Header&) const = default;
};
static_assert(sizeof(Header) == 96);

struct Segment {
    std::uint64_t address, memory_size, flags, file_size;
};

struct Relocation {
    std::uint64_t address, kind, value;
    std::int64_t addend;
};

struct Import {
    std::string nid, name, library, module;
    std::uint32_t type;
    std::uint64_t address{};
    bool pending = false;
};

struct Export { Import symbol; std::uint32_t binding{}; std::uint64_t offset{}, size{}; };

struct ModuleMetadata { std::uint64_t init{}, fini{}, flags{}, exports{}; };
// The linker publishes addresses to other images. Keep those addresses stable
// across a stop/start while giving the new instance fresh writable segments.
struct ModuleRestartData {
    struct DataSegment {
        Segment segment;
        std::vector<unsigned char> initialized;
    };
    std::vector<DataSegment> data;
    std::vector<Relocation> relocations;
    void Capture(const unsigned char* base, std::span<const Segment> segments);
    void Restore(unsigned char* base, std::span<const Import> imports) const;
};
Header ReadImageHeader(Reader& reader, bool module);
ModuleMetadata ReadModuleMetadata(Reader& reader, const Header& header);
// The caller owns a reservation covering header.image_size.
std::vector<Segment> LoadImageSegments(Reader& reader, const Header& header, unsigned char* base);
bool ContainsImageRange(std::span<const Segment> segments, std::uint64_t offset,
                        std::uint64_t bytes, bool executable = false);
void ReadImageSymbols(Reader& reader, const Header& header, const ModuleMetadata& module,
                      std::span<const Segment> segments, std::vector<Import>& imports,
                      std::vector<Export>& exports);
std::vector<Relocation> ApplyImageRelocations(Reader& reader, const Header& header, unsigned char* base,
                                              std::span<const Segment> segments, std::span<const Import> imports,
                                              ModuleRestartData* restart = nullptr);
void ProtectImageSegments(unsigned char* base, std::span<const Segment> segments);
}
