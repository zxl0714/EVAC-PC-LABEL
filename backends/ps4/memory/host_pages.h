#pragma once
#include <cstddef>
#include <cstdint>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace kt::memory::host {
#ifdef _WIN32
inline constexpr unsigned NoAccess = PAGE_NOACCESS, ReadOnly = PAGE_READONLY, ReadWrite = PAGE_READWRITE;
#else
inline constexpr unsigned NoAccess = PROT_NONE, ReadOnly = PROT_READ, ReadWrite = PROT_READ | PROT_WRITE;
#endif
struct Region {
    std::uintptr_t begin{}, end{};
    unsigned protection{};
    bool shared{}, writable{};
};
// Query the first region ending after the address, including when it follows a hole.
bool Query(std::uintptr_t address, Region& result) noexcept;
inline bool Contains(const Region& region, std::uintptr_t address) noexcept {
    return region.begin <= address && address < region.end;
}
inline bool Protect(void* address, std::size_t bytes, unsigned protection) noexcept {
#ifdef _WIN32
    DWORD previous{};
    return VirtualProtect(address, bytes, protection, &previous) != 0;
#else
    return mprotect(address, bytes, static_cast<int>(protection)) == 0;
#endif
}
}
