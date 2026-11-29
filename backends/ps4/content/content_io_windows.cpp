#include "content_io.h"
#include "common/windows_drive.h"
#include <windows.h>
#include <algorithm>

namespace kt::content {
namespace fs = std::filesystem;
namespace {
[[noreturn]] void Invalid(const char* message) {throw std::runtime_error(message);}
}
namespace host {
bool CheckPath(const fs::path& path) {
    std::vector<fs::path> ancestors;
    for (auto current = path; !current.empty();) {
        ancestors.push_back(current);
        const auto parent = current.parent_path(); if (parent == current) { break; } current = parent;
    }
    std::reverse(ancestors.begin(), ancestors.end());
    for (std::size_t i = 0; i < ancestors.size(); ++i) {
        const auto attributes = GetFileAttributesW(ancestors[i].c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const auto error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) { return false; }
            Invalid("Cannot inspect content path");
        }
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) && !cave::IsWineDriveRoot(ancestors[i])) { Invalid("Reparse points are not supported in content paths"); }
        if (i + 1 < ancestors.size() && !(attributes & FILE_ATTRIBUTE_DIRECTORY)) { throw NotDirectory("Content path parent is not a directory"); }
    }
    return true;
}
std::unique_ptr<ReadOnlyFile> Open(const fs::path& root, const fs::path& relative, bool allow_directory) {
    const auto path = relative.empty() ? root : root / relative;
    if (!CheckPath(path)) { return {}; }
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) { Invalid("Cannot open existing content file read-only"); }
    struct Guard { HANDLE value; ~Guard() { if (value != INVALID_HANDLE_VALUE) { CloseHandle(value); } } } guard{handle};
    BY_HANDLE_FILE_INFORMATION info{}; FILE_BASIC_INFO basic{}; FILE_STANDARD_INFO standard{};
    if (!GetFileInformationByHandle(handle, &info) || !GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic)) ||
        !GetFileInformationByHandleEx(handle, FileStandardInfo, &standard, sizeof(standard)) ||
        standard.EndOfFile.QuadPart < 0 || standard.AllocationSize.QuadPart < 0 ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || (!allow_directory && standard.Directory)) { Invalid("Invalid content file handle"); }
    const auto needed = GetFinalPathNameByHandleW(handle, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!needed || needed > 32768) { Invalid("Cannot resolve content file handle"); }
    std::wstring final(needed, L'\0');
    const auto length = GetFinalPathNameByHandleW(handle, final.data(), needed, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!length || length >= needed) { Invalid("Cannot resolve content file handle"); } final.resize(length);
    if (final.starts_with(L"\\\\?\\UNC\\")) { final = L"\\\\" + final.substr(8); }
    else if (final.starts_with(L"\\\\?\\")) { final.erase(0, 4); }
    if (_wcsicmp(final.c_str(), path.lexically_normal().c_str()) != 0) { Invalid("Content file resolved outside its selected path"); }
    const NodeInfo node{standard.Directory != FALSE, info.dwVolumeSerialNumber, info.nFileIndexLow, info.nNumberOfLinks,
        standard.Directory ? 0 : static_cast<std::uint64_t>(standard.EndOfFile.QuadPart), static_cast<std::uint64_t>(standard.AllocationSize.QuadPart),
        static_cast<std::uint64_t>(basic.LastAccessTime.QuadPart), static_cast<std::uint64_t>(basic.LastWriteTime.QuadPart),
        static_cast<std::uint64_t>(basic.ChangeTime.QuadPart), static_cast<std::uint64_t>(basic.CreationTime.QuadPart)};
    auto file = std::make_unique<ReadOnlyFile>(handle, node); guard.value = INVALID_HANDLE_VALUE; return file;
}
}  // namespace host
ReadOnlyFile::~ReadOnlyFile() { CloseHandle(handle_); }
std::size_t ReadOnlyFile::ReadPhysical(std::uint64_t offset,std::span<std::byte> output) {
    if (output.size()) {
        LARGE_INTEGER position{}; position.QuadPart = static_cast<LONGLONG>(offset);
        if (!SetFilePointerEx(handle_, position, nullptr, FILE_BEGIN)) { Invalid("Content seek failed"); }
    }
    std::size_t total = 0;
    while (total < output.size()) {
        const auto chunk = static_cast<DWORD>((std::min)(output.size() - total, std::size_t{1} << 30)); DWORD received{};
        if (!ReadFile(handle_, output.data() + total, chunk, &received, nullptr)) { Invalid("Content read failed"); }
        total += received; if (received != chunk) { break; }
    }
    return total;
}
}  // namespace kt::content
