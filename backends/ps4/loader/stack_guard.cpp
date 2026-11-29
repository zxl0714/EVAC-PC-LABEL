#include "image_memory.h"
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace cave::ps4 {
namespace {
constexpr std::size_t kPage = 4096;
}

std::uint64_t* CreateGuestStackGuard() {
#ifdef _WIN32
    auto* guard = static_cast<std::uint64_t*>(VirtualAlloc(nullptr, kPage, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous;
    if (guard && BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(guard), sizeof(*guard),
                                BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0 &&
        *guard && VirtualProtect(guard, kPage, PAGE_READONLY, &previous)) return guard;
#else
    auto* guard = static_cast<std::uint64_t*>(mmap(nullptr, kPage, PROT_READ | PROT_WRITE,
                                                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (guard == MAP_FAILED) guard = nullptr;
    if (guard && getentropy(guard, sizeof(*guard)) == 0 && *guard &&
        mprotect(guard, kPage, PROT_READ) == 0) return guard;
#endif
    ReleaseGuestStackGuard(guard);
    throw std::runtime_error("Cannot initialize a read-only guest stack guard");
}

void ReleaseGuestStackGuard(std::uint64_t* guard) noexcept {
    if (!guard) return;
#ifdef _WIN32
    VirtualFree(guard, 0, MEM_RELEASE);
#else
    munmap(guard, kPage);
#endif
}
}
