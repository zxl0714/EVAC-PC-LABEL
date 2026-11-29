#include "common/verification_store.h"
#include "backends/ps2/disc_image.h"
#include <fcntl.h>
#include <glib.h>
#include <linux/magic.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>
#include <ctime>
#include <memory>
#include <stdexcept>

namespace cave {
namespace {
struct Descriptor {
    int fd;
    ~Descriptor() { if(fd>=0)close(fd); }
};

struct stat FileStatus(int fd) {
    struct stat status{};
    if(fstat(fd,&status)!=0 || !S_ISREG(status.st_mode))
        throw std::runtime_error("Cannot verify a non-regular or unreadable file");
    return status;
}

bool SameRevision(const struct stat& left,const struct stat& right) {
    return left.st_dev==right.st_dev && left.st_ino==right.st_ino && left.st_size==right.st_size &&
        left.st_mtim.tv_sec==right.st_mtim.tv_sec && left.st_mtim.tv_nsec==right.st_mtim.tv_nsec &&
        left.st_ctim.tv_sec==right.st_ctim.tv_sec && left.st_ctim.tv_nsec==right.st_ctim.tv_nsec;
}

std::string Identity(int fd,const struct stat& status,uint64_t offset,uint64_t bytes,bool logical) {
    struct statfs volume{};
    if(fstatfs(fd,&volume)!=0)return {};
    switch(volume.f_type) {
        case EXT4_SUPER_MAGIC: case BTRFS_SUPER_MAGIC: case XFS_SUPER_MAGIC: case TMPFS_MAGIC: break;
        default: return {};  // Remote and translated filesystems may report a synthetic change time.
    }
    // Two writes in the current filesystem clock tick can have the same timestamp.
    timespec now{};
    const auto changed=status.st_ctim;
    if(clock_gettime(CLOCK_REALTIME_COARSE,&now)!=0 || changed.tv_sec<=0 ||
       changed.tv_sec>now.tv_sec || (changed.tv_sec==now.tv_sec && changed.tv_nsec>=now.tv_nsec))return {};
    std::string stamp="linux-file-v1";
    auto append=[&](const auto& value){stamp.append(reinterpret_cast<const char*>(&value),sizeof(value));};
    append(volume.f_fsid);append(status.st_dev);append(status.st_ino);append(status.st_size);
    append(status.st_mtim.tv_sec);append(status.st_mtim.tv_nsec);append(changed.tv_sec);append(changed.tv_nsec);
    append(offset);append(bytes);append(logical);
    return verification::DigestText(stamp);
}
}

std::string verification::DigestText(std::string_view bytes) {
    std::unique_ptr<char,decltype(&g_free)> digest(g_compute_checksum_for_data(G_CHECKSUM_SHA256,
        reinterpret_cast<const guchar*>(bytes.data()),bytes.size()),g_free);
    if(!digest)throw std::bad_alloc();
    return digest.get();
}

std::string VerificationCache::DigestRange(const fs::path& file,uint64_t offset,uint64_t bytes,bool logical_disc) {
    Descriptor source{open(file.c_str(),O_RDONLY|O_CLOEXEC|O_NONBLOCK)};
    if(source.fd<0)throw std::runtime_error("Cannot open file for verification: "+file.string());
    const auto before=FileStatus(source.fd);
    const auto identity=Identity(source.fd,before,offset,bytes,logical_disc);
    if(!identity.empty()) {
        const auto found=entries_.find(identity);
        if(found!=entries_.end()){++hits;return found->second;}
    }
    // Opening through this descriptor keeps the same inode even if the pathname is replaced.
    const auto pinned=fs::path("/proc/self/fd")/std::to_string(source.fd);
    std::string digest;
    if(logical_disc) {
        const auto format=ps2::DiscImage::IsChd(file)?ps2::DiscImage::Format::Chd:ps2::DiscImage::Format::Iso;
        ps2::DiscImage disc(pinned,format);
        digest=Sha256Range(disc,disc.Size(),offset,bytes);
    } else {
        digest=Sha256Range(pinned,offset,bytes);
    }
    ++reads;bytes_read+=bytes;
    struct stat current{};
    if(stat(file.c_str(),&current)!=0 || !SameRevision(before,current) || !SameRevision(before,FileStatus(source.fd)))
        throw std::runtime_error("File changed during verification: "+file.string());
    if(!identity.empty()) {
        entries_[identity]=digest;
        pending_[identity]=digest;
    }
    return digest;
}

void VerificationCache::Flush() noexcept {
    if(pending_.empty() || path_.empty())return;
    try {
        fs::create_directories(directory_);
        Descriptor directory{open(directory_.c_str(),O_RDONLY|O_CLOEXEC|O_DIRECTORY|O_NOFOLLOW)};
        if(directory.fd<0 || flock(directory.fd,LOCK_EX|LOCK_NB)!=0)return;
        const auto text=verification::Merge(path_,pending_);
        if(!text.empty() && g_file_set_contents_full(path_.c_str(),text.data(),gssize(text.size()),
            G_FILE_SET_CONTENTS_CONSISTENT,0600,nullptr))pending_.clear();
    } catch(...) {}  // An unavailable cache only costs a data read on the next launch.
}
}
