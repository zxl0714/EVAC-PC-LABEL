#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <rex/logging.h>
#include <rex/system/xmemory.h>

int main() {
    rex::InitLoggingEarly();
    rex::InitLogging(rex::BuildLogConfig(nullptr, "off", {}));
    rex::memory::Memory memory;
    if (!memory.Initialize()) {
        std::cerr << "Guest memory initialization failed\n";
        return 1;
    }

    // Every guest view must be anonymous before control passes to the game.
    // An exit shortcut or a killed game can bypass the Memory destructor.
    std::ifstream maps("/proc/self/maps");
    std::string line;
    unsigned views = 0;
    while (std::getline(maps, line)) {
        if (line.find("/dev/shm/xenia_memory_") != std::string::npos) {
            std::cerr << "Found a named guest mapping: " << line << '\n';
            return 1;
        }
        if (line.find("/memfd:xenia_memory (deleted)") != std::string::npos) ++views;
    }
    if (views < 2) {
        std::cerr << "Guest memory views did not share an anonymous backing file\n";
        return 1;
    }
    std::_Exit(0);
}
