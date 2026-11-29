#include "image_memory.h"
#ifdef _WIN32
#include <Windows.h>
#else
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <sys/mman.h>
#endif

namespace cave::ps4 {
namespace {
#ifdef _WIN32
constexpr auto invalid_size = ERROR_INVALID_PARAMETER;
#else
constexpr auto invalid_size = EINVAL;
#endif
unsigned char* ReserveAt(std::uintptr_t base, std::size_t bytes, unsigned long& error) noexcept {
    auto* wanted = reinterpret_cast<void*>(base);
#ifdef _WIN32
    auto* address = VirtualAlloc(wanted, bytes, MEM_RESERVE, PAGE_NOACCESS);
    error = address ? ERROR_SUCCESS : GetLastError();
#else
    auto* address = mmap(wanted, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (address == MAP_FAILED) {
        error = errno;
        return nullptr;
    }
    // Older kernels may treat an unknown NOREPLACE flag as an ordinary hint.
    if (address != wanted) {
        munmap(address, bytes);
        error = EEXIST;
        return nullptr;
    }
    error = 0;
#endif
    return static_cast<unsigned char*>(address);
}
#ifndef _WIN32
void SearchLowRange(ImageReservation& result) noexcept {
    auto* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) { result.error = errno; return; }
    std::uintptr_t cursor = kImageAllocationAlignment;
    char* line = nullptr;
    std::size_t capacity = 0;
    result.error = ENOMEM;
    while (cursor < kImageAddressLimit) {
        unsigned long first{}, last{};
        if (getline(&line, &capacity, maps) < 0) {
            if (std::ferror(maps)) { result.error = errno; break; }
            first = last = kImageAddressLimit;
        } else if (std::sscanf(line, "%lx-%lx", &first, &last) != 2 || first >= last) {
            result.error = EINVAL;
            break;
        }
        ++result.regions_queried;
        const auto end = std::min<std::uintptr_t>(first, kImageAddressLimit);
        if (cursor < end) {
            result.largest_free_region = std::max(result.largest_free_region, end - cursor);
            while (result.bytes <= end - cursor) {
                result.address = ReserveAt(cursor, result.bytes, result.error);
                if (result.address || (result.error != EEXIST && result.error != EPERM)) break;
                cursor += kImageAllocationAlignment;
            }
            if (result.address || (result.error != EEXIST && result.error != EPERM && result.error != ENOMEM)) break;
        }
        if (last >= kImageAddressLimit) break;
        cursor = std::max(cursor, (last + kImageAllocationAlignment - 1) & ~(kImageAllocationAlignment - 1));
    }
    std::free(line);
    std::fclose(maps);
}
#endif
}
ImageReservation ReserveImageMemory(std::uint64_t bytes) noexcept {
    ImageReservation result;
    if (!bytes || bytes > kMaximumImageBytes) {
        result.error = invalid_size;
        return result;
    }
    result.bytes = static_cast<std::size_t>((bytes + kImageAllocationAlignment - 1) &
                                          ~(std::uint64_t(kImageAllocationAlignment) - 1));
    // Preserve existing image placement before looking for other free ranges.
    for (unsigned pass = 0; pass < 2; ++pass) {
        for (std::uintptr_t preferred = pass ? 0x08000000 : 0x10000000;
             preferred <= 0x78000000; preferred += 0x10000000) {
            if (result.bytes > kImageAddressLimit - preferred) continue;
            auto& attempt = result.preferred_attempts[result.attempt_count++];
            attempt.address = preferred;
            result.address = ReserveAt(preferred, result.bytes, result.error);
            if (result.address) return result;
            attempt.error = result.error;
        }
    }
    // Fixed candidates can all be occupied even when large usable gaps remain.
    // Query actual regions instead; VirtualAlloc remains the atomic ownership
    // check. A concurrent allocation may invalidate a query, so advance by at
    // least one allocation unit and re-query without ever looping in place.
    result.searched_range = true;
#ifdef _WIN32
    result.error = ERROR_NOT_ENOUGH_MEMORY;
    for (std::uintptr_t cursor = kImageAllocationAlignment;
         result.bytes <= kImageAddressLimit - cursor;) {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<void*>(cursor), &info, sizeof(info))) {
            result.error = GetLastError();
            break;
        }
        ++result.regions_queried;
        const auto base = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        const auto end = base + (info.RegionSize < kImageAddressLimit - base ?
                                 info.RegionSize : kImageAddressLimit - base);
        if (end <= cursor) { result.error = ERROR_INVALID_ADDRESS; break; }
        if (info.State == MEM_FREE && end - cursor > result.largest_free_region)
            result.largest_free_region = end - cursor;
        if (info.State == MEM_FREE && result.bytes <= end - cursor) {
            result.address = static_cast<unsigned char*>(VirtualAlloc(
                reinterpret_cast<void*>(cursor), result.bytes, MEM_RESERVE, PAGE_NOACCESS));
            if (result.address) { result.error = ERROR_SUCCESS; return result; }
            result.error = GetLastError();
            if (result.error != ERROR_INVALID_ADDRESS) break;
            cursor += kImageAllocationAlignment;
        } else {
            cursor = (end + kImageAllocationAlignment - 1) & ~(kImageAllocationAlignment - 1);
        }
    }
#else
    SearchLowRange(result);
#endif
    return result;
}
}
