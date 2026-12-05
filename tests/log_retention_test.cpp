#include "launcher/log_retention.h"
#include "common/launch.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

int main() {
    using namespace cave;
    using namespace cave::launcher::reports;
    const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root=fs::temp_directory_path()/("evac-log-retention-"+std::to_string(stamp));
    if (!fs::create_directory(root)) return 1;
    try {
        fs::create_directories(root/"user-data");
        std::ofstream(root/"user-data/config.ini")<<"[community]\nnickname=Test\n";
        const auto logs=root/"logs/garegga";
        const auto oldest=logs/"run-20261201T000000000Z-100";
        const auto failure=logs/"run-20261201T000000000Z-101";
        for (unsigned i=0;i<35;++i) {
            const auto run=logs/("run-20261201T000000000Z-"+std::to_string(100+i));
            fs::create_directories(run);
            const auto result=run/"result.json";
            std::ofstream(result) << "{\"exitCode\":" << (i==1?3:0) << "}";
            auto date=fs::file_time_type::clock::now()-std::chrono::hours(100-i);
            fs::last_write_time(result,date); fs::last_write_time(run,date);
        }
        std::ofstream(logs/"player-notes.txt")<<"keep";
        {
            GameSession active(root);
            std::thread cleanup([&]{PruneLogs(root);});
            cleanup.join();
            if (!fs::exists(oldest)) throw std::runtime_error("Pruned during play");
        }
        {
            LogAccess uploading(root/"logs",false);
            std::thread cleanup([&]{PruneLogs(root);});
            cleanup.join();
            if (!fs::exists(oldest)) throw std::runtime_error("Pruned during upload");
        }
        PruneLogs(root);
        if (fs::exists(oldest) || !fs::exists(failure) || !fs::exists(logs/"player-notes.txt") ||
            std::distance(fs::directory_iterator(logs),fs::directory_iterator{})!=31)
            throw std::runtime_error("Incorrect retained sessions");
        const auto oversized=logs/"run-20261101T000000000Z-777";
        fs::create_directories(oversized);
        const auto trace=oversized/"stdout.jsonl";
        std::ofstream(trace).close();
        fs::resize_file(trace,513ull<<20);
        const auto old=fs::file_time_type::clock::now()-std::chrono::days(30);
        fs::last_write_time(trace,old); fs::last_write_time(oversized,old);
        std::ofstream(root/"user-data/config.ini")<<"[game.garegga]\ndata_dir=logs/garegga\n";
        PruneLogs(root);
        if (!fs::exists(trace)) throw std::runtime_error("Pruned configured game data");
        std::ofstream(root/"user-data/config.ini")<<"[community]\nnickname=Test\n";
        PruneLogs(root);
        if (fs::exists(trace) || !fs::exists(failure)) throw std::runtime_error("Disk quota failed");
        fs::remove_all(root);
        std::cout<<"Log retention: PASS\n"; return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<" ("<<root<<")\n"; return 1;
    }
}
