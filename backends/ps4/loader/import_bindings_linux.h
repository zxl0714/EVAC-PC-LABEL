#pragma once
#include "image_reader.h"

namespace cave::ps4 {
// An imported function can be copied out of the GOT before its module starts.
// Each such address stays executable for the lifetime of its importing image.
class ImportBindings {
public:
    explicit ImportBindings(std::size_t count);
    ~ImportBindings();
    ImportBindings(const ImportBindings&) = delete;
    ImportBindings& operator=(const ImportBindings&) = delete;
    std::uintptr_t Function(std::size_t index, std::uintptr_t unresolved);
    void Seal();
    void Bind(std::size_t index, const Import& symbol, std::uintptr_t target,
              unsigned char* base, std::span<const Segment> segments, std::span<const Relocation> slots);
private:
    unsigned char* mapping_{};
    std::size_t count_{}, extent_{}, page_{};
};
}
