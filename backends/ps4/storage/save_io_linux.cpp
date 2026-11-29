#include "save_io.h"
#include <cerrno>
#include <fcntl.h>
#include <glib.h>
#include <linux/openat2.h>
#include <sys/file.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <unistd.h>
#include <cstdio>

namespace kt::save::io {
namespace {
[[noreturn]] void SystemError(const char* message) {
    const int code = errno;
    Error error = Error::Io;
    switch (code) {
    case ENOENT: error = Error::NotFound; break;
    case EEXIST: error = Error::Exists; break;
    case EWOULDBLOCK: case EBUSY: error = Error::Busy; break;
    case ENOSPC: case EDQUOT: error = Error::NoSpace; break;
    case EPERM: case EACCES: error = Error::Permission; break;
    case ELOOP: error = Error::Invalid; break;
    case ENOTDIR: error = Error::NotDirectory; break;
    case EISDIR: error = Error::Directory; break;
    case EROFS: error = Error::ReadOnly; break;
    }
    throw Failure(error, message, code);
}
// Resolve every ancestor without following links, in the same syscall as the open.
Handle OpenPath(const fs::path& path, int flags, unsigned mode = 0) {
    open_how options{};
    options.flags = flags | O_CLOEXEC | O_NOFOLLOW;
    options.mode = mode;
    options.resolve = RESOLVE_NO_SYMLINKS;
    Handle result(static_cast<int>(syscall(SYS_openat2, AT_FDCWD, path.c_str(), &options, sizeof(options))));
    if (result.value < 0) SystemError("Cannot open save path");
    return result;
}
struct stat Status(int fd) {
    struct stat info{};
    if (fstat(fd, &info) < 0) SystemError("Cannot inspect save file");
    return info;
}
std::uint64_t GuestTime(const timespec& time) {
    constexpr std::int64_t epoch = 11644473600LL;
    return time.tv_sec < -epoch ? 0 : static_cast<std::uint64_t>(time.tv_sec + epoch) * 10000000 + time.tv_nsec / 100;
}
}

void Handle::Reset() noexcept { if (value >= 0) close(std::exchange(value, invalid)); }
Handle DirectoryGuard(const fs::path& path) { return OpenPath(path, O_RDONLY | O_DIRECTORY); }
DirectoryId Identity(NativeHandle directory) {
    const auto info = Status(directory);
    if (!S_ISDIR(info.st_mode) || !info.st_ino) throw Failure(Error::Invalid, "Save directory has no identity");
    return {static_cast<std::uint32_t>(info.st_dev), static_cast<std::uint32_t>(info.st_ino >> 32),
            static_cast<std::uint32_t>(info.st_ino)};
}
kt::content::NodeInfo Node(NativeHandle handle) {
    const auto info = Status(handle);
    const bool directory = S_ISDIR(info.st_mode);
    if (!directory && !S_ISREG(info.st_mode)) throw Failure(Error::Invalid, "Unexpected save file type");
    auto created = GuestTime(info.st_ctim);
    struct statx extended{};
    if (statx(handle, "", AT_EMPTY_PATH, STATX_BTIME, &extended) == 0 && (extended.stx_mask & STATX_BTIME))
        created = GuestTime({extended.stx_btime.tv_sec, extended.stx_btime.tv_nsec});
    return {directory, static_cast<std::uint32_t>(info.st_dev), static_cast<std::uint32_t>(info.st_ino),
        static_cast<std::uint32_t>(info.st_nlink), directory ? 0 : static_cast<std::uint64_t>(info.st_size),
        static_cast<std::uint64_t>(info.st_blocks) * 512, GuestTime(info.st_atim), GuestTime(info.st_mtim),
        GuestTime(info.st_ctim), created};
}
Kind Inspect(const fs::path& path) {
    Handle parent;
    try { parent = DirectoryGuard(path.parent_path()); }
    catch (const Failure& failure) {
        if (failure.error == Error::NotFound) return Kind::Missing;
        throw;
    }
    struct stat info{};
    if (fstatat(parent.value, path.filename().c_str(), &info, AT_SYMLINK_NOFOLLOW) < 0) {
        if (errno == ENOENT) return Kind::Missing;
        SystemError("Cannot inspect save entry");
    }
    if (S_ISDIR(info.st_mode)) return Kind::Directory;
    if (S_ISREG(info.st_mode)) return Kind::File;
    return Kind::Link;
}
Handle OpenFile(const fs::path& path, OpenOptions options) {
    int flags = options.write || options.create ? (options.read ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (options.create) flags |= O_CREAT;
    if (options.exclusive) flags |= O_EXCL;
    if (options.sync) flags |= O_DSYNC;
    auto file = OpenPath(path, flags | O_NONBLOCK, options.create ? 0600 : 0);
    (void)Node(file.value);
    return file;
}
Handle LockFile(const fs::path& path) {
    auto file = OpenFile(path, {.read=true, .write=true, .create=true});
    const auto info = Node(file.value);
    if (info.directory || info.links != 1) throw Failure(Error::Invalid, "Invalid save slot lock file");
    if (flock(file.value, LOCK_EX | LOCK_NB) < 0) SystemError("Save slot is owned by another mount");
    return file;
}
std::size_t Read(NativeHandle file, std::span<std::byte> bytes) {
    ssize_t count;
    do { count = read(file, bytes.data(), bytes.size()); } while (count < 0 && errno == EINTR);
    if (count < 0) SystemError("Cannot read save file");
    return static_cast<std::size_t>(count);
}
std::size_t Write(NativeHandle file, std::span<const std::byte> bytes) {
    ssize_t count;
    do { count = write(file, bytes.data(), bytes.size()); } while (count < 0 && errno == EINTR);
    if (count < 0) SystemError("Cannot write save file");
    return static_cast<std::size_t>(count);
}
void Seek(NativeHandle file, std::uint64_t offset) {
    if (lseek(file, static_cast<off_t>(offset), SEEK_SET) < 0) SystemError("Cannot seek save file");
}
void Truncate(NativeHandle file) { if (ftruncate(file, 0) < 0) SystemError("Cannot truncate save file"); }
void Flush(NativeHandle file) {
    int result;
    do { result = fsync(file); } while (result < 0 && errno == EINTR);
    if (result < 0) SystemError("Cannot flush save file");
}
void FlushDirectory(NativeHandle directory) { Flush(directory); }
void CopyTimes(NativeHandle from, NativeHandle to) {
    const auto info = Status(from);
    const timespec times[]{info.st_atim, info.st_mtim};
    if (futimens(to, times) < 0) SystemError("Cannot preserve save timestamps");
}
void Touch(NativeHandle file) {
    const timespec times[]{{0, UTIME_OMIT}, {0, UTIME_NOW}};
    if (futimens(file, times) < 0) SystemError("Cannot update save metadata timestamp");
}
void MakeDirectory(const fs::path& path, bool exclusive) {
    auto parent = DirectoryGuard(path.parent_path());
    if (mkdirat(parent.value, path.filename().c_str(), 0700) < 0) {
        if (!exclusive && errno == EEXIST) return;
        SystemError("Cannot create save directory");
    }
    FlushDirectory(parent.value);
}
void RemoveEntry(const fs::path& path, bool directory) {
    auto parent = DirectoryGuard(path.parent_path());
    if (unlinkat(parent.value, path.filename().c_str(), directory ? AT_REMOVEDIR : 0) < 0)
        SystemError("Cannot remove save entry");
    FlushDirectory(parent.value);
}
void MoveEntry(const fs::path& from, const fs::path& to, bool replace) {
    auto source = DirectoryGuard(from.parent_path());
    auto target = DirectoryGuard(to.parent_path());
    if (renameat2(source.value, from.filename().c_str(), target.value, to.filename().c_str(),
                  replace ? 0 : RENAME_NOREPLACE) < 0) SystemError("Cannot publish save transaction");
    FlushDirectory(target.value);
    if (from.parent_path() != to.parent_path()) FlushDirectory(source.value);
}
void RandomBytes(std::span<std::byte> bytes) {
    while (!bytes.empty()) {
        const auto count = getrandom(bytes.data(), bytes.size(), 0);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) SystemError("Cannot create save generation");
        bytes = bytes.subspan(static_cast<std::size_t>(count));
    }
}
fs::path Utf8Path(std::string_view input) {
    if (!g_utf8_validate(input.data(), input.size(), nullptr)) throw Failure(Error::Invalid, "Invalid UTF-8 save path");
    return fs::path(input);
}
void LogFilesystem(const fs::path& root) {
    struct statfs info{};
    if (statfs(root.c_str(), &info) == 0)
        std::printf("{\"event\":\"native_save_filesystem\",\"magic\":%lu}\n", static_cast<unsigned long>(info.f_type));
}
}
