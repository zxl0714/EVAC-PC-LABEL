#include "image_reader.h"
#include <algorithm>
#include <cstring>
#ifdef _WIN32
#include <Windows.h>
#else
#include <sys/mman.h>
#endif

namespace cave::ps4 {
namespace {
constexpr std::uint64_t kPage = 4096;
std::uint64_t AlignPage(std::uint64_t bytes) { return (bytes + kPage - 1) & ~(kPage - 1); }
}
Header ReadImageHeader(Reader& reader, bool module) {
    const auto header = reader.Value<Header>();
    if (std::memcmp(header.magic.data(), module ? "KTMODULE" : "KTPROBE1", 8) || (header.capabilities & ~7ull) ||
        (module && (header.capabilities & 4)) ||
        !header.image_size || header.image_size > kMaximumImageBytes || header.entry >= header.image_size ||
        !header.segments || header.segments > 32 || header.imports > 10000 ||
        header.relocations > 1000000 || header.procparam >= header.image_size) {
        throw std::runtime_error("Invalid native probe header");
    }
    return header;
}

ModuleMetadata ReadModuleMetadata(Reader& reader, const Header& header) {
    const auto info = reader.Value<ModuleMetadata>();
    if (header.entry || header.procparam || !(info.flags & 1) || (info.flags & ~3ull) || info.exports > 10000)
        throw std::runtime_error("Invalid no-TLS module metadata");
    return info;
}

std::vector<Segment> LoadImageSegments(Reader& reader, const Header& header, unsigned char* base) {
    std::vector<Segment> segments;
    segments.reserve(static_cast<std::size_t>(header.segments));
    std::uint64_t previous_end = 0;
    for (std::uint64_t i = 0; i < header.segments; ++i) {
        const auto segment = reader.Value<Segment>();
        if (segment.address % kPage || !segment.memory_size || segment.address < previous_end ||
            segment.file_size > segment.memory_size || segment.address >= header.image_size ||
            segment.memory_size > header.image_size - segment.address || segment.flags & ~7ull) {
            throw std::runtime_error("Invalid native probe segment");
        }
        const auto bytes = static_cast<std::size_t>(AlignPage(segment.memory_size));
#ifdef _WIN32
        const bool committed = VirtualAlloc(base + segment.address, bytes, MEM_COMMIT, PAGE_READWRITE) != nullptr;
#else
        const bool committed = mprotect(base + segment.address, bytes, PROT_READ | PROT_WRITE) == 0;
#endif
        if (!committed) {
            throw std::runtime_error("Cannot commit game segment");
        }
        reader.Read(base + segment.address, static_cast<std::size_t>(segment.file_size));
        segments.push_back(segment);
        previous_end = AlignPage(segment.address + segment.memory_size);
    }
    return segments;
}

bool ContainsImageRange(std::span<const Segment> segments, std::uint64_t address, std::uint64_t bytes,
              bool executable) {
    for (const auto& segment : segments) {
        const auto extent = executable ? segment.file_size : segment.memory_size;
        if (address >= segment.address && bytes <= extent &&
            address - segment.address <= extent - bytes &&
            (!executable || (segment.flags & 1))) {
            return true;
        }
    }
    return false;
}

void ReadImageSymbols(Reader& reader, const Header& header, const ModuleMetadata& module,
                      std::span<const Segment> segments, std::vector<Import>& imports,
                      std::vector<Export>& exports) {
    imports.reserve(static_cast<std::size_t>(header.imports));
    for (std::uint64_t i = 0; i < header.imports; ++i) {
        Import import{reader.String(), reader.String(), reader.String(), reader.String(), reader.Value<std::uint32_t>()};
        if (import.nid.empty() || (import.type != 1 && import.type != 2)) {
            throw std::runtime_error("Unsupported import symbol kind");
        }
        imports.push_back(std::move(import));
    }
    if (module.exports) {
        exports.reserve(static_cast<std::size_t>(module.exports));
        for (std::uint64_t i = 0; i < module.exports; ++i) {
            Export item{{reader.String(), reader.String(), reader.String(), reader.String(), reader.Value<std::uint32_t>()},
                        reader.Value<std::uint32_t>(), reader.Value<std::uint64_t>(), reader.Value<std::uint64_t>()};
            if (item.symbol.nid.empty() || item.symbol.library.empty() || item.symbol.module.empty() ||
                (item.symbol.type != 1 && item.symbol.type != 2) || (item.binding != 1 && item.binding != 2) ||
                !ContainsImageRange(segments, item.offset, (std::max<std::uint64_t>)(1, item.size), item.symbol.type == 2)) {
                throw std::runtime_error("Invalid module export");
            }
            for (const auto& prior : exports) {
                if (prior.symbol.nid.substr(0, prior.symbol.nid.find('#')) == item.symbol.nid.substr(0, item.symbol.nid.find('#')) &&
                    prior.symbol.library == item.symbol.library && prior.symbol.module == item.symbol.module) {
                    throw std::runtime_error("Duplicate module export");
                }
            }
            exports.push_back(std::move(item));
        }
    }
}

namespace {
void ApplyRelocation(unsigned char* base, const Relocation& relocation, std::span<const Import> imports) {
    std::uint64_t value = relocation.value;
    if (relocation.kind == 0) value += reinterpret_cast<std::uint64_t>(base);
    if (relocation.kind == 1) value = imports[static_cast<std::size_t>(relocation.value)].address;
    value += static_cast<std::uint64_t>(relocation.addend);
    std::memcpy(base + relocation.address, &value, sizeof(value));
}
}

void ModuleRestartData::Capture(const unsigned char* base, std::span<const Segment> segments) {
    for (const auto& segment : segments) {
        if (!(segment.flags & 2)) continue;
        const auto* start = base + segment.address;
        data.push_back({segment, {start, start + segment.file_size}});
    }
}

void ModuleRestartData::Restore(unsigned char* base, std::span<const Import> imports) const {
    for (const auto& [segment, initialized] : data) {
        auto* start = base + segment.address;
        if (!initialized.empty()) std::memcpy(start, initialized.data(), initialized.size());
        std::memset(start + initialized.size(), 0, segment.memory_size - initialized.size());
    }
    for (const auto& relocation : relocations) ApplyRelocation(base, relocation, imports);
}

std::vector<Relocation> ApplyImageRelocations(Reader& reader, const Header& header, unsigned char* base,
                                              std::span<const Segment> segments, std::span<const Import> imports,
                                              ModuleRestartData* restart) {
    std::vector<Relocation> import_relocations;
    for (std::uint64_t i = 0; i < header.relocations; ++i) {
        const auto relocation = reader.Value<Relocation>();
        if (!ContainsImageRange(segments, relocation.address, 8) || relocation.kind > 2 ||
            (relocation.kind == 1 && relocation.value >= imports.size())) {
            throw std::runtime_error("Invalid native probe relocation");
        }
        if (relocation.kind == 1) import_relocations.push_back(relocation);
        if (restart && std::any_of(segments.begin(), segments.end(), [&](const Segment& segment) {
            return (segment.flags & 2) && relocation.address >= segment.address &&
                   relocation.address - segment.address < segment.memory_size;
        })) {
            restart->relocations.push_back(relocation);
        }
        ApplyRelocation(base, relocation, imports);
    }
    return import_relocations;
}

void ProtectImageSegments(unsigned char* base, std::span<const Segment> segments) {
    for (const auto& segment : segments) {
        auto* address = base + segment.address;
        const auto bytes = static_cast<std::size_t>(AlignPage(segment.memory_size));
        const auto flags = segment.flags;
#ifdef _WIN32
        const DWORD protection = (flags & 1)
            ? ((flags & 2) ? PAGE_EXECUTE_READWRITE : ((flags & 4) ? PAGE_EXECUTE_READ : PAGE_EXECUTE))
            : ((flags & 2) ? PAGE_READWRITE : ((flags & 4) ? PAGE_READONLY : PAGE_NOACCESS));
        DWORD previous;
        const bool success = VirtualProtect(address, bytes, protection, &previous) != 0;
#else
        const int protection = ((flags & 1) ? PROT_EXEC : 0) | ((flags & 2) ? PROT_WRITE : 0) |
                               ((flags & 4) ? PROT_READ : 0);
        const bool success = mprotect(address, bytes, protection) == 0;
#endif
        if (!success) throw std::runtime_error("Cannot protect game segment");
    }
}
}
