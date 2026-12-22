#include "common/game_session_linux.h"
#include "common/launch.h"
#include <sys/file.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdexcept>
#include <cerrno>
#include <system_error>

namespace cave {
namespace {
struct Locks {
    int directory{-1}, file{-1};
    ~Locks() {
        if(file>=0) close(file);
        if(directory>=0) close(directory);
    }
};

bool Lock(int fd,int mode,const fs::path& path,bool allow_unsupported) {
    while(flock(fd,mode|LOCK_NB)!=0) {
        const int error=errno;
        if(error==EINTR)continue;
        if(allow_unsupported && (error==EBADF || error==ENOTSUP || error==ENOSYS || error==EINVAL))
            return false;
        if(error==EWOULDBLOCK)
            throw std::runtime_error("A game or collection operation is already running in "+Utf8(path));
        throw std::system_error(error,std::generic_category(),"Cannot lock "+Utf8(path));
    }
    return true;
}

void OpenLocks(Locks& locks,const fs::path& path,bool collection) {
    locks.directory=open(path.c_str(),O_CLOEXEC|O_RDONLY|O_DIRECTORY);
    if(locks.directory<0)throw std::system_error(errno,std::generic_category(),"Cannot open "+Utf8(path));
    // Older players take an exclusive directory lock. Keep coordinating with them,
    // but let unrelated shared readers coexist with a running collection.
    if(Lock(locks.directory,collection?LOCK_SH:LOCK_EX,path,true) && !collection)return;
    // Profile locks only need this fallback on mounts without directory locking.
    // Never unlink the file. The open description owns the lock, not the pathname.
    locks.file=openat(locks.directory,".evac-game.lock",O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK,0600);
    if(locks.file<0)throw std::system_error(errno,std::generic_category(),"Cannot open game lock in "+Utf8(path));
    struct stat st{};
    if(fstat(locks.file,&st)!=0)throw std::system_error(errno,std::generic_category(),"Cannot inspect game lock in "+Utf8(path));
    if(!S_ISREG(st.st_mode))throw std::runtime_error("Invalid game lock in "+Utf8(path));
    Lock(locks.file,LOCK_EX,path/".evac-game.lock",false);
}
}

int LockLinuxDirectory(const fs::path& directory) {
    Locks locks;
    OpenLocks(locks,directory,false);
    int& held=locks.file>=0?locks.file:locks.directory;
    const int fd=held;
    held=-1;
    return fd;
}
GameSession::GameSession(const fs::path& root) {
    auto locks=std::make_unique<Locks>();
    OpenLocks(*locks,root,true);
    handle_=locks.release();
}
GameSession::~GameSession() {
    delete static_cast<Locks*>(handle_);
}
}
