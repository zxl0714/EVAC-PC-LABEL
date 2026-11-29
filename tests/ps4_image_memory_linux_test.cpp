#include "backends/ps4/loader/image_memory.h"
#include "backends/ps4/loader/import_bindings_linux.h"
#include <sys/mman.h>
#include <array>
#include <cerrno>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
using namespace cave::ps4;
void Check(bool okay, const char* message) {
    if (!okay) throw std::runtime_error(message);
}
struct Mapping {
    void* address;
    std::size_t size;
};
struct Mappings {
    std::vector<Mapping> owned;
    ~Mappings() { for (const auto& mapping : owned) munmap(mapping.address, mapping.size); }
    void Keep(const ImageReservation& image) {
        Check(image.address && !image.error, "Image reservation failed");
        owned.push_back({image.address, image.bytes});
        const auto base = reinterpret_cast<std::uintptr_t>(image.address);
        Check(base && !(base % kImageAllocationAlignment) && base < kImageAddressLimit &&
              image.bytes <= kImageAddressLimit - base, "Image outside guest range");
    }
};
int BeforeBinding(int x) { return x + 1; }
int AfterBinding(int x) { return x * 2; }
void CheckLateBinding() {
    ImportBindings bindings(2);
    const auto saved = reinterpret_cast<int(*)(int)>(bindings.Function(0, reinterpret_cast<std::uintptr_t>(&BeforeBinding)));
    bindings.Seal();
    Check(saved(9) == 10, "Initial function import");
    Import function{}; function.type = 2;
    bindings.Bind(0, function, reinterpret_cast<std::uintptr_t>(&AfterBinding), nullptr, {}, {});
    Check(saved(9) == 18, "Previously copied guest function pointer did not update");
    Mappings image;
    const auto reserved = ReserveImageMemory(4096);
    image.Keep(reserved);
    auto* cells = reinterpret_cast<std::uint64_t*>(reserved.address);
    Check(!mprotect(cells, 4096, PROT_READ | PROT_WRITE), "Cannot create data fixture");
    Import data{}; data.type = 1; data.address = 0x1200;
    cells[0] = data.address + 8;
    cells[1] = 0x8765;
    Check(!mprotect(cells, 4096, PROT_READ), "Cannot seal fixture");
    std::array<Relocation, 2> relocations{{{0, 0, 1, 8}, {8, 0, 1, 8}}};
    std::array<Segment, 1> segments{{{0, 4096, 4, 4096}}};
    bindings.Bind(1, data, 0x2400, reserved.address, segments, relocations);
    Check(cells[0] == 0x2408 && cells[1] == 0x8765, "Data relocation discarded addend or guest write");
}

void CheckReservations() {
    for (std::uint64_t invalid : {std::uint64_t{0}, kMaximumImageBytes + 1, UINT64_MAX}) {
        const auto image = ReserveImageMemory(invalid);
        Check(!image.address && image.error == EINVAL && !image.attempt_count, "Invalid extent accepted");
    }
    {
        Mappings normal;
        normal.Keep(ReserveImageMemory(1));
        normal.Keep(ReserveImageMemory(kMaximumImageBytes));
    }
    Mappings occupied, games;
    for (std::uintptr_t base = 0x08000000; base <= 0x78000000; base += 0x08000000) {
        auto* wanted = reinterpret_cast<void*>(base);
        auto* page = mmap(wanted, 4096, PROT_READ | PROT_WRITE,
                          MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (page == MAP_FAILED && errno == EEXIST) continue;
        Check(page == wanted, "Cannot establish occupied candidate");
        occupied.owned.push_back({page,4096});
        *static_cast<unsigned char*>(page) = 0xa7;
    }
    for (unsigned i=0; i<3; ++i) {
        const auto image = ReserveImageMemory(8 * 1024 * 1024 + 1);
        games.Keep(image);
        Check(image.searched_range && image.attempt_count == 15 && image.regions_queried &&
              image.largest_free_region >= image.bytes, "Fallback skipped available range");
        Check(image.bytes == 8 * 1024 * 1024 + kImageAllocationAlignment, "Invalid image alignment");
        auto* last_page = image.address + image.bytes - 4096;
        Check(mprotect(last_page, 4096, PROT_READ | PROT_WRITE) == 0, "Cannot commit image segment");
        last_page[4095] = 0x53;
        Check(last_page[4095] == 0x53, "Cannot write image segment");
    }
    for (const auto& mapping : occupied.owned)
        Check(*static_cast<unsigned char*>(mapping.address) == 0xa7, "Replaced existing allocation");
}
}
int main() {
    try { CheckReservations(); CheckLateBinding(); }
    catch (const std::exception& error) { std::fprintf(stderr,"%s\n",error.what()); return 1; }
    return 0;
}
