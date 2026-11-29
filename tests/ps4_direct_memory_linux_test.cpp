#include "native_diagnostics.h"
#include "native_host_timing.h"
#include "native_memory.h"
#include "native_mspace.h"

#include <cstdio>
#include <cstdlib>

void SetNativeErrno(int) {}
void TraceNativeApi(const char*, std::uint64_t, const void*) {}
[[noreturn]] void UnsupportedApi(const char* name, std::uint64_t, const void*) {
    std::fprintf(stderr, "Unexpected guest API in direct-memory test: %s\n", name);
    std::abort();
}
bool EmitNativeHostOperation(const char*, const char*, std::uint64_t, const void*,
                             std::uint64_t, std::uint64_t, std::uint64_t) noexcept { return true; }

int main() {
    return MemorySelfTest() && MspaceSelfTest() ? 0 : 1;
}
