#include "common/game_session_linux.h"
#include "common/launch.h"
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdexcept>
#include <cerrno>
#include <system_error>
namespace cave {
int LockLinuxDirectory(const fs::path& directory) {
    int fd=open(directory.c_str(),O_CLOEXEC|O_RDONLY|O_DIRECTORY);
    if(fd<0)throw std::system_error(errno,std::generic_category(),"Cannot open "+Utf8(directory));
    bool fallback=false;
    for(;;) {
        if(flock(fd,LOCK_EX|LOCK_NB)==0)return fd;
        const int error=errno;
        if(error==EINTR)continue;
        // Some network/removable mounts require a writable regular file for an exclusive lock.
        // Never switch lock targets on contention with another game.
        if(!fallback && (error==EBADF || error==ENOTSUP || error==ENOSYS || error==EINVAL)) {
            const int file=openat(fd,".evac-game.lock",O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK,0600);
            const int open_error=errno;
            close(fd);
            if(file<0)throw std::system_error(open_error,std::generic_category(),"Cannot open game lock in "+Utf8(directory));
            fd=file;
            fallback=true;
            continue;
        }
        close(fd);
        if(error==EWOULDBLOCK)throw std::runtime_error("A game is already running in "+Utf8(directory));
        throw std::system_error(error,std::generic_category(),"Cannot lock "+Utf8(directory));
    }
}
GameSession::GameSession(const fs::path& root) {
    auto fd=std::make_unique<int>(-1);
    *fd=LockLinuxDirectory(root);
    handle_=fd.release();
}
GameSession::~GameSession() {
    const std::unique_ptr<int> fd(static_cast<int*>(handle_));
    if(fd)close(*fd);
}
}
