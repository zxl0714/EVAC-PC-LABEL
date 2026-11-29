#pragma once
#include "host_pages.h"

namespace kt::memory::test {
class Page {
    static constexpr std::size_t size = 4096;
    void* address{};
public:
    Page() {
#ifdef _WIN32
        address = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        address = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (address == MAP_FAILED) address = nullptr;
#endif
    }
    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;
    ~Page() { Reset(); }
    void* Get() const { return address; }
    bool Protect(unsigned protection) const { return address && host::Protect(address, size, protection); }
    bool Reset() {
        if (!address) return true;
#ifdef _WIN32
        if (!VirtualFree(address, 0, MEM_RELEASE)) return false;
#else
        if (munmap(address, size) != 0) return false;
#endif
        address = nullptr;
        return true;
    }
};
}
