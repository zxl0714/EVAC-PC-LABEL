#include "guest_heap.h"
#include "native_libc.h"
#include "native_sync.h"
#include "native_time.h"
#include "native_equeue.h"
#include "native_display_clock.h"
#include "native_host_timing.h"
#include "native_cxx.h"
#include "native_diagnostics.h"
#include "native_math.h"
#include "native_format.h"
#include "native_memory.h"
#include <cstring>
#include <string_view>
#include <array>
#include <cerrno>
#include "native_text.h"

#include <cstdio>
#include <cstdlib>

void SetNativeErrno(int) {}
void TraceNativeApi(const char*, std::uint64_t, const void*) {}
[[noreturn]] void UnsupportedApi(const char* name, std::uint64_t, const void*) {
    std::fprintf(stderr, "Unexpected guest API in libc test: %s\n", name);
    std::abort();
}

bool EmitNativeHostOperation(const char*, const char*, std::uint64_t, const void*,
                             std::uint64_t, std::uint64_t, std::uint64_t) noexcept { return true; }

bool CheckFormat() {
    using Snprintf = int(*)(char*, std::size_t, const char*, ...);
    const auto format = reinterpret_cast<Snprintf>(ResolveFormatImport("eLdDw6l0-bU"));
    if (!format) return false;
    char out[128]{};
    const auto size = format(out, sizeof(out), "%.*f %s %d %d %d %ld %p", 2, 1.25, "text",
                             1, 2, 3, 4294967297L, reinterpret_cast<void*>(0x1234));
    const char* expected = "1.25 text 1 2 3 4294967297 1234";
    return size == static_cast<int>(std::strlen(expected)) && std::strcmp(out, expected) == 0 &&
           format(out, 4, "%.1f %.1f", 1.5, 2.5) == 7 && std::strcmp(out, "1.5") == 0;
}

bool CheckRankingScan() {
    using Sscanf = int (*)(const char*, const char*, ...);
    const auto scan = reinterpret_cast<Sscanf>(ResolveFormatImport("1Pk0qZQGeWo#c#c"));
    if (!scan) return false;
    int field = -1, score = -1;
    if (scan("U3=8787", "U%d=%d", &field, &score) != 2 || field != 3 || score != 8787)
        return false;
    return scan("U2=bad", "U%d=%d", &field, &score) == 1 && field == 2 && score == 8787;
}

bool CheckWideFormat() {
    using Swprintf = int(*)(char16_t*, std::size_t, const char16_t*, ...);
    const auto format = reinterpret_cast<Swprintf>(ResolveFormatImport("nJz16JE1txM"));
    if (!format) return false;
    std::array<char16_t, 64> out{};
    const auto result = format(out.data(), out.size(), u"%ls/%lc/%ld/%.1f", u"蜂🐝", 0x7d46, 4294967297L, 1.25);
    const std::u16string_view expected = u"蜂🐝/絆/4294967297/1.2";
    if (result != static_cast<int>(expected.size()) || out.data() != expected) return false;
    out.fill(u'q');
    errno = 73;
    return format(out.data(), 4, u"%0200d", 1) == -1 && std::u16string_view(out.data()) == u"000" &&
           out[4] == u'q' && format(nullptr, 0, u"") == 0 && format(nullptr, 0, u"x") == -1 && errno == 73;
}

int main() {
    return EqueueSelfTest() && DisplayClockSelfTest() && LibcMemorySelfTest() && TimeSelfTest() && CheckFormat() && CheckRankingScan() && CheckWideFormat() && GuestHeapSelfTest() && CxxGuardSelfTest() && MathSelfTest() && TextSelfTest() && MutexSelfTest() && ConditionSelfTest() ? 0 : 1;
}
