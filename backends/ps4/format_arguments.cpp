#include "format_arguments.h"
#include "native_diagnostics.h"
#include "native_memory.h"
#include "native_async_log.h"
#include "memory/host_read.h"
#include <stdexcept>
#include <cerrno>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <new>

namespace kt::format {
namespace {
void HostArguments(std::vector<std::uint64_t>& slots, std::va_list& arguments) {
#ifdef _WIN32
    arguments = reinterpret_cast<std::va_list>(slots.data());
#else
    // All supported conversions consume one eight-byte stack slot. Use the
    // SysV overflow area for both integer and floating-point arguments.
    static_assert(sizeof(std::va_list) == sizeof(SysvArguments));
    SysvArguments stack_args{48, 176, reinterpret_cast<const unsigned char*>(slots.data()), nullptr};
    std::memcpy(&arguments, &stack_args, sizeof(arguments));
#endif
}
}

[[gnu::noinline]] int Format(char* destination, std::size_t size, const char* format, const SysvArguments* input, const void* caller, const char* api) {
    if (!format || (!destination && size)) { SetNativeErrno(22); return -1; }
    try {
        const auto length = ::strnlen(format, 65537);
        if (length > 65536) { UnsupportedFormat("native_format_format_limit", length); }
        auto converted = Convert(std::string_view(format, length), input);
        std::va_list arguments;
        HostArguments(converted.slots, arguments);
        const auto result = std::vsnprintf(destination, size, converted.format.c_str(), arguments);
        if (result < 0) { UnsupportedFormat("native_format_host_failure"); }
        static std::atomic_flag traced = ATOMIC_FLAG_INIT;
        if (!traced.test_and_set()) { TraceNativeApi(api, static_cast<unsigned>(result), caller); }
        return result;
    } catch (const FormatError& error) { UnsupportedApi(error.name, error.detail, caller); }
    catch (const std::bad_alloc&) { SetNativeErrno(12); return -1; }
    catch (...) { UnsupportedApi("native_format_host_exception", 0, caller); }
}

ScanFormat ConvertScan(std::string_view format, const SysvArguments* input) {
    ArgumentReader reader(input); ScanFormat result;
    for (std::size_t i = 0; i < format.size();) {
        const auto value = format[i++]; result.converted.format += value;
        if (value != '%') { continue; }
        if (i < format.size() && format[i] == '%') { result.converted.format += format[i++]; continue; }
        const bool suppressed = i < format.size() && format[i] == '*';
        if (suppressed) { result.converted.format += format[i++]; }
        std::uint64_t width{}; const auto digits = i;
        while (i < format.size() && Digit(format[i])) {
            width = width * 10 + static_cast<unsigned>(format[i] - '0');
            if (width > 1024 * 1024) { UnsupportedFormat("native_scan_width_limit", width); }
            result.converted.format += format[i++];
        }
        if (i != digits && !width) { UnsupportedFormat("native_scan_zero_width"); }
        std::string length;
        if (i < format.size() && In("hljztL", format[i])) {
            length += format[i++];
            if (i < format.size() && (length == "h" || length == "l") && format[i] == length[0]) { length += format[i++]; }
        }
        if (i == format.size() || !In("diouxX", format[i]) || length == "L") { UnsupportedFormat("native_scan_conversion"); }
        const bool wide = length == "l" || length == "ll" || length == "j" || length == "z" || length == "t";
        result.converted.format += wide ? "ll" : length; result.converted.format += format[i++];
        if (!suppressed) {
            if (result.sizes.size() == 1024) { UnsupportedFormat("native_scan_argument_limit"); }
            result.converted.slots.push_back(reader.Next());
            result.sizes.push_back(wide ? 8 : length == "hh" ? 1 : length == "h" ? 2 : 4);
        }
    }
    return result;
}
static std::string ScanString(const char* text, std::size_t limit) {
    std::string result;
    const auto address = reinterpret_cast<std::uintptr_t>(text);
    for (std::size_t offset = 0; offset <= limit; ++offset) {
        char value{};
        if (!address || offset > UINTPTR_MAX - address ||
            kt::memory::ReadHostBytes(reinterpret_cast<const void*>(address + offset), &value, 1) != 1) { throw std::invalid_argument("scan pointer"); }
        if (!value) { return result; }
        result += value;
    }
    UnsupportedFormat("native_scan_string_limit", limit);
}
[[gnu::noinline]] int Scan(const char* supplied, const char* format, const SysvArguments* input, const void* caller) {
    struct SavedErrno { int value = errno; ~SavedErrno() { errno = value; } } saved_error;
    try {
        const auto source = ScanString(supplied, 1024 * 1024), pattern = ScanString(format, 65536);
        auto converted = ConvertScan(pattern, input);
        std::vector<NativeHostWrite> leases;
        for (std::size_t index = 0; index < converted.sizes.size(); ++index) {
            auto lease = BeginNativeHostWrite(reinterpret_cast<void*>(converted.converted.slots[index]), converted.sizes[index]);
            if (!lease) { SetNativeErrno(22); return -1; }
            leases.push_back(std::move(lease));
        }
        std::va_list arguments;
        HostArguments(converted.converted.slots, arguments);
        const auto result = std::vsscanf(source.c_str(), converted.converted.format.c_str(), arguments);
        static std::atomic<unsigned> traces{};
        if (traces.fetch_add(1) < 16) {
            TraceNativeApi("sscanf", static_cast<unsigned>(result), caller);
            std::printf("{\"event\":\"native_scan\",\"outputs\":%zu,\"assigned\":%d}\n", converted.sizes.size(), result);
        }
        return result;
    } catch (const FormatError& error) { UnsupportedApi(error.name, error.detail, caller); }
    catch (const std::invalid_argument&) { SetNativeErrno(22); return -1; }
    catch (const std::bad_alloc&) { SetNativeErrno(12); return -1; }
    catch (...) { UnsupportedApi("native_scan_host_failure", 0, caller); }
}

int SecureFormat(char* destination,std::size_t size,const char* format,const SysvArguments* arguments,const void* caller) {
    struct SavedErrno {int value=errno;~SavedErrno(){errno=value;}} saved;
    const auto constraint=[&](unsigned code) {
        static std::atomic<unsigned> count{};
        if (count.fetch_add(1)<16) NativeLogf("{\"event\":\"native_runtime_constraint\",\"api\":\"sprintf_s\",\"code\":%u}\n",code);
        // This supplied libc's default handler reports, then returns. The
        // wrapper returns zero, not the Windows CRT's negative error result.
        return 0;
    };
    if (!destination || !size || size>static_cast<std::size_t>((std::numeric_limits<std::ptrdiff_t>::max)())) return constraint(22);
    auto lease=BeginNativeHostWrite(destination,size);
    if (!lease) return constraint(22);
    if (!format) {destination[0]=0;return constraint(22);}
    const auto required=Format(nullptr,0,format,arguments,caller,"sprintf_s");
    if (required<0 || static_cast<std::size_t>(required)>=size) {destination[0]=0;return constraint(34);}
    return Format(destination,size,format,arguments,caller,"sprintf_s");
}
}
