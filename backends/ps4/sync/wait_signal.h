#pragma once
#include <atomic>
#include <cstdint>
#include <new>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <linux/futex.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <ctime>
#endif

namespace kt::sync {
inline constexpr std::uint32_t infinite = UINT32_MAX;
static_assert(sizeof(std::atomic<int>) == 4 && std::atomic<int>::is_always_lock_free);

// A timeout or a spurious wake is handled by the caller's result/deadline loop.
inline unsigned ParkAddress(std::atomic<int>& value, int expected, std::uint32_t ms) noexcept {
#ifdef _WIN32
    if (WaitOnAddress(&value, &expected, sizeof(expected), ms)) return 0;
    const auto error = GetLastError();
    return error == ERROR_TIMEOUT ? 0 : error;
#else
    const timespec timeout{ms / 1000, static_cast<long>(ms % 1000) * 1000000};
    const auto rc = syscall(SYS_futex, &value, FUTEX_WAIT_PRIVATE, expected, ms == infinite ? nullptr : &timeout, nullptr, 0);
    return rc == 0 || errno == EAGAIN || errno == EINTR || errno == ETIMEDOUT ? 0 : errno;
#endif
}
inline unsigned WakeAddress(std::atomic<int>& value) noexcept {
#ifdef _WIN32
    WakeByAddressSingle(&value);
    return 0;
#else
    return syscall(SYS_futex, &value, FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr, 0) < 0 ? errno : 0;
#endif
}

class WaitEvent {
#ifdef _WIN32
    HANDLE handle{};
#else
    int fd = -1;
    unsigned Consume(bool& consumed) const noexcept {
        eventfd_t ignored;
        int result;
        do { result = eventfd_read(fd, &ignored); } while (result < 0 && errno == EINTR);
        consumed = result == 0;
        return consumed || errno == EAGAIN ? 0 : errno;
    }
#endif
public:
    explicit WaitEvent(bool enable) {
        if (!enable) return;
#ifdef _WIN32
        handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!handle) throw std::bad_alloc();
#else
        fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        if (fd < 0) throw std::bad_alloc();
#endif
    }
    WaitEvent(const WaitEvent&) = delete;
    WaitEvent& operator=(const WaitEvent&) = delete;
    ~WaitEvent() {
#ifdef _WIN32
        if (handle) CloseHandle(handle);
#else
        if (fd >= 0) close(fd);
#endif
    }
    unsigned Signal() const noexcept {
#ifdef _WIN32
        return SetEvent(handle) ? 0 : GetLastError();
#else
        int result;
        do { result = eventfd_write(fd, 1); } while (result < 0 && errno == EINTR);
        return result == 0 ? 0 : errno;
#endif
    }
    unsigned Reset() const noexcept {
#ifdef _WIN32
        return ResetEvent(handle) ? 0 : GetLastError();
#else
        bool consumed{};
        return Consume(consumed);
#endif
    }
    unsigned Wait(std::uint32_t ms, bool& consumed) const noexcept {
#ifdef _WIN32
        const auto status = WaitForSingleObject(handle, ms);
        consumed = status == WAIT_OBJECT_0;
        return consumed || status == WAIT_TIMEOUT ? 0 : GetLastError();
#else
        pollfd entry{fd, POLLIN, 0};
        const auto result = poll(&entry, 1, ms == infinite ? -1 : static_cast<int>(ms));
        consumed = false;
        if (result < 0) return errno == EINTR ? 0 : errno;
        if (!result) return 0;
        if (!(entry.revents & POLLIN)) return EIO;
        return Consume(consumed);
#endif
    }
};
}
