#pragma once
#include <cerrno>
#ifdef _WIN32
#include <windows.h>
#endif

namespace kt::diagnostics {
struct HostErrorState {
#ifdef _WIN32
    DWORD system = GetLastError();
#endif
    int crt = errno;

    void Restore() const noexcept {
        errno = crt;
#ifdef _WIN32
        SetLastError(system);
#endif
    }
    bool operator==(const HostErrorState&) const = default;
};

struct PreserveHostErrors {
    HostErrorState saved;
    ~PreserveHostErrors() { saved.Restore(); }
};
}
