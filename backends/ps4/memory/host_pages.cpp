#include "host_pages.h"
#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace kt::memory::host {
#ifdef _WIN32
bool Query(std::uintptr_t address, Region& out) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info))) return false;
    const auto begin = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
    if (info.RegionSize > UINTPTR_MAX - begin) return false;
    const bool accessible = info.State == MEM_COMMIT && !(info.Protect & PAGE_GUARD);
    const auto rights = info.Protect & 0xffu;
    out = {begin, begin + info.RegionSize, accessible ? info.Protect : NoAccess,
           accessible && info.Type == MEM_MAPPED,
           accessible && (rights == PAGE_READWRITE || rights == PAGE_WRITECOPY ||
                          rights == PAGE_EXECUTE_READWRITE || rights == PAGE_EXECUTE_WRITECOPY)};
    return true;
}
#else
namespace {
bool Hex(const char*& input, const char* end, std::uintptr_t& value) noexcept {
    const auto* start = input;
    while (input != end) {
        unsigned digit;
        if (*input >= '0' && *input <= '9') digit = *input - '0';
        else if (*input >= 'a' && *input <= 'f') digit = *input - 'a' + 10;
        else break;
        if (value > (UINTPTR_MAX - digit) / 16) return false;
        value = value * 16 + digit;
        ++input;
    }
    return input != start;
}
bool Parse(const char* p, const char* end, Region& region) noexcept {
    std::uintptr_t first{}, last{};
    if (!Hex(p, end, first) || p == end || *p++ != '-' || !Hex(p, end, last) ||
        first >= last || end - p < 5 || *p++ != ' ') return false;
    const unsigned rights = (p[0] == 'r' ? PROT_READ : 0) | (p[1] == 'w' ? PROT_WRITE : 0) |
                            (p[2] == 'x' ? PROT_EXEC : 0);
    region = {first, last, rights, p[3] == 's', p[1] == 'w'};
    return true;
}
}
bool Query(std::uintptr_t address, Region& out) noexcept {
    // Also used on an already-resolved write fault. Keep this path free of stdio, allocation and locks.
    const int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buffer[4096], prefix[80];
    std::size_t length{};
    bool found = false;
    while (!found) {
        const auto count = read(fd, buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        for (ssize_t i = 0; i < count; ++i) {
            if (buffer[i] != '\n') {
                if (length < sizeof(prefix)) prefix[length++] = buffer[i];
                continue;
            }
            Region region;
            if (Parse(prefix, prefix + length, region) && address < region.end) {
                out = region;
                found = true;
                break;
            }
            length = 0;
        }
    }
    close(fd);
    return found;
}
#endif
}
