#include "format_arguments.h"
#include "native_diagnostics.h"
#include "native_memory.h"
#include "native_async_log.h"
#include <cerrno>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <new>

namespace kt::format {
[[gnu::noinline]] int Format(char* destination, std::size_t size, const char* format, const SysvArguments* input, const void* caller, const char* api) {
    if (!format || (!destination && size)) { SetNativeErrno(22); return -1; }
    try {
        const auto length = ::strnlen(format, 65537);
        if (length > 65536) { UnsupportedFormat("native_format_format_limit", length); }
        auto converted = Convert(std::string_view(format, length), input);
#ifdef _WIN32
        auto arguments = reinterpret_cast<std::va_list>(converted.slots.data());
#else
        // All supported conversions consume one eight-byte stack slot. Use the
        // SysV overflow area for both integer and floating-point arguments.
        static_assert(sizeof(std::va_list) == sizeof(SysvArguments));
        SysvArguments stack_args{48, 176, reinterpret_cast<const unsigned char*>(converted.slots.data()), nullptr};
        std::va_list arguments;
        std::memcpy(&arguments, &stack_args, sizeof(arguments));
#endif
        const auto result = std::vsnprintf(destination, size, converted.format.c_str(), arguments);
        if (result < 0) { UnsupportedFormat("native_format_host_failure"); }
        static std::atomic_flag traced = ATOMIC_FLAG_INIT;
        if (!traced.test_and_set()) { TraceNativeApi(api, static_cast<unsigned>(result), caller); }
        return result;
    } catch (const FormatError& error) { UnsupportedApi(error.name, error.detail, caller); }
    catch (const std::bad_alloc&) { SetNativeErrno(12); return -1; }
    catch (...) { UnsupportedApi("native_format_host_exception", 0, caller); }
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
