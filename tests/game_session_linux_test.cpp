#include "common/launch.h"
#include "common/game_session_linux.h"
#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>
#include <iostream>
#include <stdexcept>

int main() {
    using namespace cave;
    char tmp[]="/tmp/evac-session-XXXXXX";
    if(!mkdtemp(tmp))return 1;
    const fs::path root(tmp);
    try {
        const auto expect_busy=[&] {
            try { GameSession second(root); }
            catch(const std::runtime_error& e) {
                if(std::string_view(e.what()).find("already running")!=std::string_view::npos)return;
                throw;
            }
            throw std::runtime_error("Concurrent player was accepted");
        };
        const int reader=open(tmp,O_CLOEXEC|O_DIRECTORY|O_RDONLY);
        if(reader<0 || flock(reader,LOCK_SH))throw std::runtime_error("Cannot create shared reader");
        {
            GameSession first(root);
            const auto child=fork();
            if(child==0) {
                try {expect_busy();_exit(0);} catch(...) {_exit(1);}
            }
            int status{};
            if(child<0 || waitpid(child,&status,0)!=child || status!=0)
                throw std::runtime_error("Cross-process exclusion failed");
        }
        {GameSession immediate_restart(root);}
        close(reader);
        const int legacy=LockLinuxDirectory(root);
        expect_busy();
        close(legacy);
        const auto file=root/".evac-game.lock";
        fs::remove(file);
        fs::create_directory(file);
        try {GameSession invalid(root);throw std::logic_error("Invalid lock was accepted");}
        catch(const std::system_error& error) {
            if(error.code().value()!=EISDIR)throw;
        }
        fs::remove(file);
        {GameSession recovered(root);}
        fs::remove_all(root);
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        fs::remove_all(root);
        return 1;
    }
}
