#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace kt::format {
struct SysvArguments {
    std::uint32_t gp_offset, fp_offset;
    const unsigned char* stack;
    const unsigned char* registers;
};
static_assert(sizeof(SysvArguments) == 24 && offsetof(SysvArguments, stack) == 8);
struct FormatError { const char* name; std::uint64_t detail; };
[[noreturn]] inline void UnsupportedFormat(const char* name, std::uint64_t detail = 0) { throw FormatError{name, detail}; }

class ArgumentReader {
public:
    explicit ArgumentReader(const SysvArguments* input) {
        if (input) { arguments_ = *input; valid_ = true; }
    }
    std::uint64_t Next(bool floating = false) {
        if (!valid_ || arguments_.gp_offset > 48 || arguments_.gp_offset % 8 || arguments_.fp_offset < 48 ||
            arguments_.fp_offset > 176 || arguments_.fp_offset % 16) { UnsupportedFormat("native_format_va_list"); }
        const unsigned char* source{};
        auto& offset = floating ? arguments_.fp_offset : arguments_.gp_offset;
        const unsigned limit = floating ? 176 : 48;
        if (offset < limit) {
            if (!arguments_.registers) { UnsupportedFormat("native_format_register_save_area"); }
            source = arguments_.registers + offset;
            offset += floating ? 16 : 8;
        } else {
            const auto stack = reinterpret_cast<std::uintptr_t>(arguments_.stack);
            if (!stack || stack % 8 || stack > (std::numeric_limits<std::uintptr_t>::max)() - 8) {
                UnsupportedFormat("native_format_overflow_area", stack);
            }
            source = arguments_.stack;
            arguments_.stack += 8;
        }
        std::uint64_t value{};
        std::memcpy(&value, source, sizeof(value));
        return value;
    }
private:
    SysvArguments arguments_{};
    bool valid_{};
};
template<typename Character> struct ConvertedData {
    std::basic_string<Character> format;
    std::vector<std::uint64_t> slots;
};
using Converted = ConvertedData<char>;
template<typename Character> bool Digit(Character value) { return value >= '0' && value <= '9'; }
template<typename Character> bool In(std::string_view choices, Character value) {
    return value >= 0 && static_cast<unsigned>(value) < 128 && choices.find(static_cast<char>(value)) != std::string_view::npos;
}
template<typename Character> ConvertedData<Character> ConvertTyped(std::basic_string_view<Character> format, const SysvArguments* input,
        std::vector<std::size_t>* wide_strings = nullptr) {
    ArgumentReader reader(input);
    ConvertedData<Character> converted;
    const auto append_ascii = [&](std::string_view value) { for (const auto c : value) { converted.format += static_cast<Character>(c); } };
    const auto take = [&](bool floating = false) {
        if (converted.slots.size() == 1024) { UnsupportedFormat("native_format_argument_limit"); }
        converted.slots.push_back(reader.Next(floating));
    };
    for (std::size_t i = 0; i < format.size();) {
        if (format[i] != '%') { converted.format += format[i++]; continue; }
        converted.format += '%'; ++i;
        if (i < format.size() && format[i] == '%') { converted.format += '%'; ++i; continue; }
        while (i < format.size() && In("-+ #0", format[i])) { converted.format += format[i++]; }
        const auto number = [&] {
            std::uint64_t value{};
            while (i < format.size() && Digit(format[i])) {
                value = value * 10 + static_cast<unsigned>(format[i] - '0');
                if (value > 0x7fffffff) { UnsupportedFormat("native_format_width_overflow", value); }
                converted.format += format[i++];
            }
        };
        if (i < format.size() && format[i] == '*') { take(); converted.format += '*'; ++i; }
        else { number(); }
        if (i < format.size() && format[i] == '.') {
            converted.format += '.'; ++i;
            if (i < format.size() && format[i] == '*') { take(); converted.format += '*'; ++i; }
            else { number(); }
        }
        std::string length;
        if (i < format.size() && In("hljztL", format[i])) {
            length += static_cast<char>(format[i++]);
            if (i < format.size() && (length == "h" || length == "l") && format[i] == length[0]) { length += format[i++]; }
        }
        if (i == format.size()) { UnsupportedFormat("native_format_incomplete_conversion"); }
        if (static_cast<unsigned>(format[i]) >= 128) { UnsupportedFormat("native_format_nonascii_conversion", static_cast<unsigned>(format[i])); }
        char type = static_cast<char>(format[i++]);
        if (std::string_view("diouxX").find(type) != std::string_view::npos) {
            if (length == "L") { UnsupportedFormat("native_format_integer_length"); }
            // The guest is LP64; Windows is LLP64. Normalize 64-bit integer
            // lengths before passing the argument slots to the host CRT.
            append_ascii(length == "l" || length == "ll" || length == "j" || length == "z" || length == "t" ? "ll" : length);
            take();
        } else if (std::string_view("fFeEgGaA").find(type) != std::string_view::npos) {
            if (!length.empty() && length != "l") { UnsupportedFormat("native_format_floating_length"); }
            take(true);
        } else if (type == 'p') {
            if (!length.empty()) { UnsupportedFormat("native_format_pointer_length"); }
            // The local libc's pointer field loads a qword and calls its
            // unsigned integer formatter with 'x' (libc +0x11826). It does
            // not use Windows %p's uppercase, fixed-16-digit spelling.
            append_ascii("ll"); type = 'x'; take();
        } else if (type == 's' || type == 'c') {
            if constexpr (std::is_same_v<Character, wchar_t>) {
                // The explicit wide forms have a known 16-bit ABI. The
                // unqualified multibyte forms need a separate locale contract.
                if (length != "l") { UnsupportedFormat("native_wide_format_multibyte_field", type); }
                if (type == 's' && wide_strings) wide_strings->push_back(converted.slots.size());
                append_ascii("l");
            } else if (!length.empty()) { UnsupportedFormat("native_format_wide_character"); }
            take();
        } else {
            // Positional args, %n, wide strings and extensions
            // need separate contracts; never let the CRT guess their layout.
            UnsupportedFormat("native_format_conversion", static_cast<unsigned char>(type));
        }
        converted.format += type;
    }
    return converted;
}
inline Converted Convert(std::string_view format, const SysvArguments* input) { return ConvertTyped<char>(format, input); }

struct ScanFormat { Converted converted; std::vector<std::size_t> sizes; };
ScanFormat ConvertScan(std::string_view format, const SysvArguments* input);
int Scan(const char* source, const char* format, const SysvArguments* input, const void* caller);

int SecureFormat(char* destination, std::size_t size, const char* format, const SysvArguments* arguments, const void* caller);
int Format(char* destination, std::size_t size, const char* format, const SysvArguments* input,
           const void* caller, const char* api = "vsnprintf");
}
