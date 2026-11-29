#include "import_bindings_linux.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <stdexcept>
#include <sys/mman.h>
#include <unistd.h>

namespace cave::ps4 {
namespace {
constexpr std::size_t stride = 16;
}
ImportBindings::ImportBindings(std::size_t count) : count_(count) {
    auto page = sysconf(_SC_PAGESIZE);
    if (count > 10000 || page <= 0) throw std::runtime_error("Invalid import table");
    if (!count) return;
    page_ = static_cast<std::size_t>(page);
    extent_ = (count * stride + page_ - 1) / page_ * page_;
    auto* block = mmap(nullptr, 2 * extent_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (block == MAP_FAILED) throw std::bad_alloc();
    mapping_ = static_cast<unsigned char*>(block);
}
ImportBindings::~ImportBindings() {
    if (mapping_) munmap(mapping_, 2 * extent_);
}
std::uintptr_t ImportBindings::Function(std::size_t index, std::uintptr_t unresolved) {
    if (index >= count_) throw std::out_of_range("Function import index");
    auto* code = mapping_ + index * stride;
    // jmp qword ptr [rip+disp32] preserves every guest register and its stack.
    code[0] = 0xff; code[1] = 0x25;
    auto delta = static_cast<std::int32_t>(extent_ - 6);
    std::memcpy(code + 2, &delta, sizeof(delta));
    std::memcpy(code + extent_, &unresolved, sizeof(unresolved));
    return reinterpret_cast<std::uintptr_t>(code);
}
void ImportBindings::Seal() {
    if (mapping_ && mprotect(mapping_, extent_, PROT_READ | PROT_EXEC)) throw std::runtime_error("Cannot seal import functions");
}
void ImportBindings::Bind(std::size_t index, const Import& symbol, std::uintptr_t target,
                          unsigned char* base, std::span<const Segment> segments, std::span<const Relocation> slots) {
    if (index >= count_ || !target) throw std::invalid_argument("Invalid import binding");
    if (symbol.type == 2) {
        auto* cell = reinterpret_cast<std::uintptr_t*>(mapping_ + extent_ + index * stride);
        std::atomic_ref(*cell).store(target, std::memory_order_release);
        return;
    }
    for (const auto& slot : slots) {
        if (slot.value != index) continue;
        const auto address = slot.address;
        const auto segment = std::find_if(segments.begin(), segments.end(), [address](const Segment& s) {
            return address >= s.address && s.memory_size >= 8 && address - s.address <= s.memory_size - 8;
        });
        if (address % 8 || segment == segments.end() || !(segment->flags & 4) || (segment->flags & 1))
            throw std::runtime_error("Invalid data import destination");
        auto* cell = reinterpret_cast<std::uintptr_t*>(base + address);
        void* page = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(cell) / page_ * page_);
        const bool readonly = !(segment->flags & 2);
        if (readonly && mprotect(page, page_, PROT_READ | PROT_WRITE)) throw std::runtime_error("Cannot update import slot");
        auto expected = symbol.address + static_cast<std::uintptr_t>(slot.addend);
        std::atomic_ref(*cell).compare_exchange_strong(expected, target + static_cast<std::uintptr_t>(slot.addend));
        if (readonly && mprotect(page, page_, PROT_READ)) throw std::runtime_error("Cannot restore import slot");
    }
}
}
