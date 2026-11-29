#include "content_io.h"
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace kt::content {
namespace fs = std::filesystem;
namespace {
struct Descriptor {
    int fd{-1};
    ~Descriptor() { if (fd >= 0) close(fd); }
};

// The guest stat adapter consumes 100 ns ticks from the Windows epoch.
std::uint64_t GuestTime(const timespec& time) {
    constexpr std::int64_t epoch = 11644473600LL;
    if (time.tv_sec < -epoch) return 0;
    return static_cast<std::uint64_t>(time.tv_sec + epoch) * 10000000 + time.tv_nsec / 100;
}
}
namespace host {
bool CheckPath(const fs::path& path) {
    fs::path current;
    for (auto part = path.begin(); part != path.end(); ++part) {
        current /= *part;
        struct stat info{};
        if (lstat(current.c_str(), &info) != 0) {
            if (errno == ENOENT) return false;
            if (errno == ENOTDIR) throw NotDirectory("Content path parent is not a directory");
            throw std::runtime_error("Cannot inspect content path");
        }
        if (S_ISLNK(info.st_mode)) throw InvalidPath("Links are not supported in content paths");
        if (std::next(part) != path.end() && !S_ISDIR(info.st_mode))
            throw NotDirectory("Content path parent is not a directory");
    }
    return true;
}

std::unique_ptr<ReadOnlyFile> Open(const fs::path& root,const fs::path& relative,bool allow_directory) {
    const auto path = relative.empty() ? root : root / relative;
    const auto components = path.relative_path();
    // Keep each parent open while resolving its child. O_NOFOLLOW applies to
    // every component, including ancestors that changed since root selection.
    Descriptor file{open("/", O_DIRECTORY | O_RDONLY | O_CLOEXEC)};
    if (file.fd < 0) throw std::runtime_error("Cannot open filesystem root");
    for (auto part = components.begin(); part != components.end(); ++part) {
        const bool last = std::next(part) == components.end();
        const int flags = last ? O_RDONLY | O_NONBLOCK : O_PATH | O_DIRECTORY;
        const int child = openat(file.fd, part->c_str(), flags | O_NOFOLLOW | O_CLOEXEC);
        if (child < 0) {
            if (errno == ENOENT) return {};
            if (errno == ENOTDIR) throw NotDirectory("Content path parent is not a directory");
            throw std::runtime_error("Cannot open content path read-only");
        }
        close(std::exchange(file.fd, child));
    }
    struct stat info{};
    if (fstat(file.fd, &info) != 0 || !(S_ISREG(info.st_mode) || (allow_directory && S_ISDIR(info.st_mode))))
        throw std::runtime_error("Invalid content file handle");
    if (fs::read_symlink(fs::path("/proc/self/fd") / std::to_string(file.fd)) != path.lexically_normal())
        throw std::runtime_error("Content file resolved outside its selected path");
    const bool directory = S_ISDIR(info.st_mode);
    auto created = GuestTime(info.st_ctim);
    struct statx extended{};
    if (statx(file.fd, "", AT_EMPTY_PATH, STATX_BTIME, &extended) == 0 && (extended.stx_mask & STATX_BTIME))
        created = GuestTime({extended.stx_btime.tv_sec, extended.stx_btime.tv_nsec});
    const NodeInfo node{directory, static_cast<std::uint32_t>(info.st_dev),
        static_cast<std::uint32_t>(info.st_ino), static_cast<std::uint32_t>(info.st_nlink),
        directory ? 0 : static_cast<std::uint64_t>(info.st_size), static_cast<std::uint64_t>(info.st_blocks) * 512,
        GuestTime(info.st_atim), GuestTime(info.st_mtim), GuestTime(info.st_ctim), created};
    auto result = std::make_unique<ReadOnlyFile>(file.fd, node);
    file.fd = -1;
    return result;
}
}  // namespace host

ReadOnlyFile::~ReadOnlyFile() { close(handle_); }
std::size_t ReadOnlyFile::ReadPhysical(std::uint64_t offset,std::span<std::byte> output) {
    std::size_t total = 0;
    while (total < output.size()) {
        const auto count = std::min(output.size() - total,std::size_t{1} << 30);
        const auto got = pread(handle_,output.data() + total,count,static_cast<off_t>(offset + total));
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) throw std::runtime_error("Content read failed");
        if (got == 0) break;
        total += static_cast<std::size_t>(got);
    }
    return total;
}
}  // namespace kt::content
