#pragma once
#include "save_store.h"
#include <utility>

namespace kt::save::io {
namespace fs = std::filesystem;
using NativeHandle = kt::content::ReadOnlyFile::NativeHandle;
#ifdef _WIN32
inline const NativeHandle invalid = reinterpret_cast<void*>(-1);
#else
inline constexpr NativeHandle invalid = -1;
#endif
struct Handle {
    NativeHandle value = invalid;
    Handle() = default;
    explicit Handle(NativeHandle handle) : value(handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, invalid)) {}
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) { Reset(); value = std::exchange(other.value, invalid); }
        return *this;
    }
    void Reset() noexcept;
    ~Handle() { Reset(); }
};
struct DirectoryId {
    std::uint32_t volume{}, high{}, low{};
    bool operator==(const DirectoryId&) const = default;
};
Handle DirectoryGuard(const fs::path& directory);
DirectoryId Identity(NativeHandle directory);
kt::content::NodeInfo Node(NativeHandle handle);
enum class Kind { Missing, Directory, File, Link };
Kind Inspect(const fs::path& path);
Handle OpenFile(const fs::path& path, OpenOptions options);
Handle LockFile(const fs::path& path);
std::size_t Read(NativeHandle handle, std::span<std::byte> bytes);
std::size_t Write(NativeHandle handle, std::span<const std::byte> bytes);
void Seek(NativeHandle handle, std::uint64_t offset);
void Truncate(NativeHandle handle);
void Flush(NativeHandle handle);
void CopyTimes(NativeHandle from, NativeHandle to);
void Touch(NativeHandle handle);
void MakeDirectory(const fs::path& path, bool exclusive);
void RemoveEntry(const fs::path& path, bool directory);
void MoveEntry(const fs::path& from, const fs::path& to, bool replace);
void FlushDirectory(NativeHandle directory);
void RandomBytes(std::span<std::byte> bytes);
fs::path Utf8Path(std::string_view input);
void LogFilesystem(const fs::path& root);
}
