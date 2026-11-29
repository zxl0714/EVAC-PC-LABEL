#include "common/game_session_linux.h"
#include "common/launch.h"
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdexcept>
namespace cave {
int LockLinuxDirectory(const fs::path& directory) {
    const int fd=open(directory.c_str(),O_CLOEXEC|O_RDONLY|O_DIRECTORY);
    if(fd<0)throw std::runtime_error("Cannot open "+Utf8(directory));
    if(flock(fd,LOCK_EX|LOCK_NB)) {
        close(fd);
        throw std::runtime_error("A game is already running in "+Utf8(directory));
    }
    return fd;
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
