#include "save_io.h"
#include "common/windows_drive.h"
#include <windows.h>
#include <bcrypt.h>
#include <cstdio>

namespace kt::save::io {
namespace {
[[noreturn]] void Fail(Error code, const char* message) { throw Failure(code, message); }
[[noreturn]] void WinFail(const char* message) {
    const auto code = GetLastError();
    auto error = Error::Io;
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) { error = Error::NotFound; }
    else if (code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS) { error = Error::Exists; }
    else if (code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION) { error = Error::Busy; }
    else if (code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL) { error = Error::NoSpace; }
    else if (code == ERROR_ACCESS_DENIED) { error = Error::Permission; }
    // Preserve the code at the failing call: RAII CloseHandle/DeleteFile during
    // unwinding may reset the thread's GetLastError before the caller sees it.
    throw Failure(error, message, code);
}
}

void Handle::Reset() noexcept { if (value != invalid) CloseHandle(std::exchange(value, invalid)); }

Handle DirectoryGuard(const fs::path& directory) {
    Handle handle(CreateFileW(directory.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (handle.value == INVALID_HANDLE_VALUE) { WinFail("Cannot guard save directory"); }
    // FileAttributeTagInfo is unavailable on some FAT/exFAT-backed volumes.
    // The basic handle query exposes both attributes we need, without following
    // a reparse point or depending on a filesystem's tag-information support.
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle.value, &info)) { WinFail("Cannot inspect save directory"); }
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && !cave::IsWineDriveRoot(directory))) {
        Fail(Error::Invalid, "Save directory is not a plain directory");
    }
    return handle;
}
kt::content::NodeInfo Node(HANDLE handle) {
    BY_HANDLE_FILE_INFORMATION info{}; FILE_STANDARD_INFO standard{}; FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandle(handle, &info) || !GetFileInformationByHandleEx(handle, FileStandardInfo, &standard, sizeof(standard)) ||
        !GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic))) { WinFail("Cannot inspect save file"); }
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) { Fail(Error::Invalid, "Reparse points are not save files"); }
    return {standard.Directory != FALSE, info.dwVolumeSerialNumber, info.nFileIndexLow, info.nNumberOfLinks,
        standard.Directory ? 0 : static_cast<std::uint64_t>(standard.EndOfFile.QuadPart), static_cast<std::uint64_t>(standard.AllocationSize.QuadPart),
        static_cast<std::uint64_t>(basic.LastAccessTime.QuadPart), static_cast<std::uint64_t>(basic.LastWriteTime.QuadPart),
        static_cast<std::uint64_t>(basic.ChangeTime.QuadPart), static_cast<std::uint64_t>(basic.CreationTime.QuadPart)};
}
DirectoryId Identity(HANDLE handle) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) { WinFail("Cannot identify save directory"); }
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) { Fail(Error::Invalid, "Save transaction directory is not plain"); }
    if (!info.nFileIndexHigh && !info.nFileIndexLow) { Fail(Error::Invalid, "Save filesystem does not provide directory identities"); }
    return {info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow};
}

Kind Inspect(const fs::path& path) {
    const auto attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return Kind::Missing;
        WinFail("Cannot inspect save entry");
    }
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) return Kind::Link;
    return (attr & FILE_ATTRIBUTE_DIRECTORY) ? Kind::Directory : Kind::File;
}
Handle OpenFile(const fs::path& path, OpenOptions options) {
    const auto disposition = options.create ? (options.exclusive ? CREATE_NEW : OPEN_ALWAYS) : OPEN_EXISTING;
    const auto access = (options.read ? GENERIC_READ : 0) | ((options.write || options.create) ? GENERIC_WRITE : 0);
    const auto sharing = options.exclusive ? 0 : FILE_SHARE_READ | FILE_SHARE_WRITE;
    Handle file(CreateFileW(path.c_str(), access, sharing, nullptr, disposition,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS | (options.sync ? FILE_FLAG_WRITE_THROUGH : 0), nullptr));
    if (file.value == invalid) WinFail("Cannot open save file");
    (void)Node(file.value);
    return file;
}
Handle LockFile(const fs::path& path) {
    Handle lease(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (lease.value == INVALID_HANDLE_VALUE) { WinFail("Save slot is owned by another mount"); }
    const auto info = Node(lease.value);
    if (info.directory || info.links != 1) { Fail(Error::Invalid, "Invalid save slot lock file"); }
    return lease;
}
std::size_t Read(NativeHandle handle, std::span<std::byte> bytes) {
    DWORD actual{};
    if (!ReadFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &actual, nullptr)) WinFail("Cannot read save file");
    return actual;
}
std::size_t Write(NativeHandle handle, std::span<const std::byte> bytes) {
    DWORD actual{};
    if (!WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &actual, nullptr)) WinFail("Cannot write save file");
    return actual;
}
void Seek(NativeHandle file, std::uint64_t offset) {
    LARGE_INTEGER position{}; position.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file, position, nullptr, FILE_BEGIN)) WinFail("Cannot seek save file");
}
void Truncate(NativeHandle file) {
    Seek(file, 0);
    if (!SetEndOfFile(file)) WinFail("Cannot truncate save file");
}
void Flush(NativeHandle file) { if (!FlushFileBuffers(file)) WinFail("Cannot flush save file"); }
void CopyTimes(NativeHandle from, NativeHandle to) {
    FILETIME created{}, accessed{}, modified{};
    if (!GetFileTime(from, &created, &accessed, &modified) || !SetFileTime(to, &created, &accessed, &modified))
        WinFail("Cannot preserve save timestamps");
}
void Touch(NativeHandle file) {
    FILETIME now{}; GetSystemTimeAsFileTime(&now);
    if (!SetFileTime(file, nullptr, nullptr, &now)) WinFail("Cannot update save metadata timestamp");
}
void MakeDirectory(const fs::path& path, bool exclusive) {
    if (!CreateDirectoryW(path.c_str(), nullptr) && (exclusive || GetLastError() != ERROR_ALREADY_EXISTS))
        WinFail("Cannot create save directory");
}
void RemoveEntry(const fs::path& path, bool directory) {
    if (!(directory ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str()))) WinFail("Cannot remove save entry");
}
void MoveEntry(const fs::path& from, const fs::path& to, bool replace) {
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
        WinFail("Cannot publish save transaction");
}
void FlushDirectory(NativeHandle) {} // Moves are performed with MOVEFILE_WRITE_THROUGH.
void RandomBytes(std::span<std::byte> bytes) {
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        Fail(Error::Io, "Cannot create save generation");
}
fs::path Utf8Path(std::string_view input) {
    std::wstring wide(input.size(), L'\0');
    const auto n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()), wide.data(), static_cast<int>(wide.size()));
    if (!n) { Fail(Error::Invalid, "Invalid UTF-8 save path"); } wide.resize(n);
    return fs::path(wide);
}
void LogFilesystem(const fs::path& root) {
    wchar_t volume[MAX_PATH]{}, filesystem[MAX_PATH]{}; DWORD flags{};
    if (GetVolumePathNameW(root.c_str(), volume, MAX_PATH) && GetVolumeInformationW(volume, nullptr, 0, nullptr, nullptr, &flags, filesystem, MAX_PATH)) {
        char name[256]{}; WideCharToMultiByte(CP_UTF8, 0, filesystem, -1, name, sizeof(name), nullptr, nullptr);
        std::printf("{\"event\":\"native_save_filesystem\",\"filesystem\":\"%s\",\"flags\":%lu}\n", name, flags);
    }
}
}
