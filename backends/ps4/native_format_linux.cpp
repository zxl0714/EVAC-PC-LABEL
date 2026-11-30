#include "format_arguments.h"
#include "native_async_log.h"
#include "native_diagnostics.h"
#include "native_format.h"
#include "memory/host_read.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <clocale>
#include <cstdarg>
#include <cwchar>
#include <locale.h>
#include <stdexcept>
#include <cstdio>

namespace {
using kt::format::SysvArguments;
using kt::format::Format;

SysvArguments Arguments(std::va_list& native) {
    static_assert(sizeof(native) == sizeof(SysvArguments));
    SysvArguments result;
    std::memcpy(&result, &native, sizeof(result));
    return result;
}

int Vsnprintf(char* dest, std::size_t size, const char* fmt, const SysvArguments* args) {
    return Format(dest, size, fmt, args, __builtin_return_address(0));
}

int Snprintf(char* dest, std::size_t size, const char* fmt, ...) {
    std::va_list native;
    va_start(native, fmt);
    auto args = Arguments(native);
    va_end(native);
    return Format(dest, size, fmt, &args, __builtin_return_address(0), "snprintf");
}

int Sscanf(const char* source, const char* fmt, ...) {
    std::va_list native;
    va_start(native, fmt);
    auto args = Arguments(native);
    const int result = kt::format::Scan(source, fmt, &args, __builtin_return_address(0));
    va_end(native);
    return result;
}

// PS4 wide characters are UTF-16 code units. Preserve each unit, including
// surrogate pairs, when adapting strings to Linux's 32-bit wchar_t.
std::wstring WideString(const char16_t* source, std::size_t limit) {
    std::wstring result;
    while (result.size() <= limit) {
        std::array<char16_t, 128> units;
        const auto count = std::min(units.size(), limit + 1 - result.size());
        const auto read = kt::memory::ReadHostBytes(source + result.size(), units.data(), count * sizeof(char16_t));
        if (read < sizeof(char16_t)) throw std::invalid_argument("wide string pointer");
        for (std::size_t i = 0; i < read / sizeof(char16_t); ++i) {
            if (!units[i]) return result;
            result.push_back(units[i]);
        }
    }
    kt::format::UnsupportedFormat("native_wide_format_string_limit", limit);
}

struct NumericLocale {
    locale_t value = newlocale(LC_NUMERIC_MASK, "C", nullptr);
    ~NumericLocale() { if (value) freelocale(value); }
};

int WideFormat(char16_t* dest, std::size_t capacity, const char16_t* fmt, const SysvArguments* input, const void* caller) {
    struct RestoreErrno { int saved = errno; ~RestoreErrno() { errno = saved; } } restore_errno;
    if (!fmt || (!dest && capacity)) { SetNativeErrno(22); return -1; }
    try {
        constexpr std::size_t limit = 16 * 1024 * 1024;
        std::vector<std::size_t> string_slots;
        auto converted = kt::format::ConvertTyped<wchar_t>(WideString(fmt, 65536), input, &string_slots);
        std::vector<std::wstring> strings;
        strings.reserve(string_slots.size());
        for (const auto slot : string_slots) {
            const auto* source = reinterpret_cast<const char16_t*>(converted.slots[slot]);
            if (source) converted.slots[slot] = reinterpret_cast<std::uintptr_t>(strings.emplace_back(WideString(source, limit)).c_str());
        }
        static const NumericLocale locale;
        if (!locale.value) kt::format::UnsupportedFormat("native_wide_format_locale");
        struct RestoreLocale { locale_t previous; ~RestoreLocale() { uselocale(previous); } } restore_locale{uselocale(locale.value)};
        const SysvArguments stack_args{48, 176, reinterpret_cast<const unsigned char*>(converted.slots.data()), nullptr};
        std::vector<wchar_t> output(128);
        for (;;) {
            std::va_list native;
            std::memcpy(&native, &stack_args, sizeof(native));
            const int written = std::vswprintf(output.data(), output.size(), converted.format.c_str(), native);
            if (written >= 0 && static_cast<std::size_t>(written) < output.size()) {
                const auto count = capacity ? std::min<std::size_t>(written, capacity - 1) : 0;
                if (capacity) {
                    std::copy_n(output.begin(), count, dest);
                    dest[count] = 0;
                }
                return count == static_cast<std::size_t>(written) ? written : -1;
            }
            if (output.size() == limit + 1) kt::format::UnsupportedFormat("native_wide_format_output_limit", limit);
            output.resize(std::min(limit + 1, output.size() * 2));
        }
    } catch (const kt::format::FormatError& e) { UnsupportedApi(e.name, e.detail, caller); }
    catch (const std::invalid_argument&) { SetNativeErrno(22); return -1; }
    catch (const std::bad_alloc&) { SetNativeErrno(12); return -1; }
}

int Vswprintf(char16_t* dest, std::size_t size, const char16_t* fmt, const SysvArguments* args) {
    return WideFormat(dest, size, fmt, args, __builtin_return_address(0));
}

int Swprintf(char16_t* dest, std::size_t size, const char16_t* fmt, ...) {
    std::va_list native;
    va_start(native, fmt);
    auto args = Arguments(native);
    va_end(native);
    return WideFormat(dest, size, fmt, &args, __builtin_return_address(0));
}

int Unbounded(char* dest, const char* fmt, const SysvArguments* args, const void* caller) {
    if (!dest) { SetNativeErrno(22); return -1; }
    const auto size = Format(nullptr, 0, fmt, args, caller, "sprintf");
    if (size < 0) return size;
    const auto written = Format(dest, static_cast<std::size_t>(size) + 1, fmt, args, caller, "sprintf");
    if (written != size) UnsupportedApi("native_unbounded_format_changed", size, caller);
    return written;
}

int SprintfS(char* dest, std::size_t size, const char* fmt, ...) {
    std::va_list native;
    va_start(native, fmt);
    auto args = Arguments(native);
    va_end(native);
    return kt::format::SecureFormat(dest, size, fmt, &args, __builtin_return_address(0));
}

int Vsprintf(char* dest, const char* fmt, const SysvArguments* args) {
    return Unbounded(dest, fmt, args, __builtin_return_address(0));
}

int Sprintf(char* dest, const char* fmt, ...) {
    std::va_list native;
    va_start(native, fmt);
    auto args = Arguments(native);
    va_end(native);
    return Unbounded(dest, fmt, &args, __builtin_return_address(0));
}

int Printf(const char* fmt, ...) {
    std::va_list native;
    va_start(native, fmt);
    auto args = Arguments(native);
    va_end(native);
    const auto* caller = __builtin_return_address(0);
    const auto size = Format(nullptr, 0, fmt, &args, caller, "printf");
    if (size <= 0) return size;
    if (size > 16 * 1024 * 1024) UnsupportedApi("native_console_message_limit", size, caller);
    try {
        constexpr std::string_view prefix = "[guest stdout] ";
        std::string message(prefix);
        message.resize(prefix.size() + size);
        const auto written = Format(message.data() + prefix.size(), size + 1, fmt, &args, caller, "printf");
        if (written != size) UnsupportedApi("native_console_format_changed", size, caller);
        WriteNativeLog(message);
        return written;
    } catch (const std::bad_alloc&) { SetNativeErrno(12); return -1; }
}
}

std::uint64_t ResolveFormatImport(std::string_view id) {
    id = id.substr(0, id.find('#'));
    if (id == "Q2V+iqvjgC0") return reinterpret_cast<std::uint64_t>(&Vsnprintf);
    if (id == "1Pk0qZQGeWo") return reinterpret_cast<std::uint64_t>(&Sscanf);
    if (id == "eLdDw6l0-bU") return reinterpret_cast<std::uint64_t>(&Snprintf);
    if (id == "nJz16JE1txM") return reinterpret_cast<std::uint64_t>(&Swprintf);
    if (id == "u0XOsuOmOzc") return reinterpret_cast<std::uint64_t>(&Vswprintf);
    if (id == "xEszJVGpybs") return reinterpret_cast<std::uint64_t>(&SprintfS);
    if (id == "hcuQgD53UxM") return reinterpret_cast<std::uint64_t>(&Printf);
    if (id == "jbz9I9vkqkk") return reinterpret_cast<std::uint64_t>(&Vsprintf);
    if (id == "tcVi5SivF7Q") return reinterpret_cast<std::uint64_t>(&Sprintf);
    return 0;
}
