#pragma once
#include <cstddef>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <sys/uio.h>
#include <unistd.h>
#endif

namespace kt::memory {
// Guest descriptors may span an unmapped page. Return only bytes copied by the OS.
inline std::size_t ReadHostBytes(const void* source, void* destination, std::size_t bytes) noexcept {
    if (!bytes) return 0;
#ifdef _WIN32
    SIZE_T received{};
    ReadProcessMemory(GetCurrentProcess(), source, destination, bytes, &received);
    return received;
#else
    iovec local{destination, bytes}, remote{const_cast<void*>(source), bytes};
    ssize_t received;
    do { received = process_vm_readv(getpid(), &local, 1, &remote, 1, 0); } while (received < 0 && errno == EINTR);
    return received > 0 ? static_cast<std::size_t>(received) : 0;
#endif
}
}
