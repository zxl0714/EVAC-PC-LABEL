#include "log_retention.h"
#include "common/settings.h"
#include "launcher/arcade_recomp.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <regex>
#include <set>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace cave::launcher::reports {
LogAccess::LogAccess(const fs::path& logs, bool exclusive) {
#ifdef _WIN32
    auto name = L"Local\\EVAC-LogMaintenance-" + CollectionIdentity(logs);
    // Reports are infrequent. Serializing readers also keeps cleanup out of a live archive.
    HANDLE handle = CreateMutexW(nullptr, FALSE, name.c_str());
    if (!handle) throw std::runtime_error("Cannot open log lock");
    const auto status = WaitForSingleObject(handle, exclusive ? 0 : INFINITE);
    if (status != WAIT_OBJECT_0 && status != WAIT_ABANDONED) {
        CloseHandle(handle); throw std::runtime_error("Logs are in use");
    }
    handle_ = reinterpret_cast<intptr_t>(handle);
#else
    int fd = open(logs.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) throw std::runtime_error("Cannot open log directory");
    if (flock(fd, exclusive ? LOCK_EX | LOCK_NB : LOCK_SH)) {
        close(fd); throw std::runtime_error("Logs are in use");
    }
    handle_ = fd;
#endif
}
LogAccess::~LogAccess() {
#ifdef _WIN32
    auto handle = reinterpret_cast<HANDLE>(handle_);
    ReleaseMutex(handle); CloseHandle(handle);
#else
    close(static_cast<int>(handle_));
#endif
}

namespace {
struct Run {
    fs::path path;
    fs::file_time_type modified;
    uintmax_t bytes{};
    bool failure{}, keep{};
};
bool FailedReceipt(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    char text[4096]{};
    input.read(text, sizeof(text));
    std::string_view receipt(text, size_t(input.gcount()));
    for (auto key : {std::string_view("exit_code="), std::string_view("\"exitCode\":")}) {
        auto at = receipt.find(key);
        if (at == receipt.npos) continue;
        auto number = receipt.substr(at + key.size());
        auto start = number.find_first_not_of(" \t");
        if (start != number.npos && number[start] != '0') return true;
    }
    return false;
}
bool Inspect(const fs::directory_entry& entry, Run& run) {
    const auto name = Utf8(entry.path().filename());
    static const std::regex session(R"(((run|startup-error)-([0-9]{8}T[0-9]{9}Z-[0-9]+(-launcher)?|[0-9]+-[0-9A-Za-z]{6}|[0-9A-Za-z]{6})))");
    static const std::regex single(R"(ps4-[0-9]+-[0-9]+\.log)");
    if (IsLinkedPath(entry.path())) return false;
    run.path = entry.path();
    run.modified = entry.last_write_time();
    if (entry.is_regular_file() && std::regex_match(name,single)) {
        run.bytes = entry.file_size(); return true;
    }
    if (!entry.is_directory() || !std::regex_match(name,session)) return false;
    run.failure = name.starts_with("startup-error-");
    for (const auto& child : fs::recursive_directory_iterator(entry.path())) {
        if (IsLinkedPath(child.path())) return false;
        if (child.is_directory()) continue;
        if (!child.is_regular_file()) return false;
        run.modified = std::max(run.modified, child.last_write_time());
        run.bytes += child.file_size();
        const auto file = Utf8(child.path().filename());
        if (child.path().extension()==".dmp" || file.starts_with("crash") ||
            file=="startup-error.txt" || file=="runtime-check.txt") run.failure=true;
        if ((file=="launcher-exit.txt" || file=="result.json") && FailedReceipt(child.path())) run.failure=true;
    }
    return true;
}
#ifdef _WIN32
void PruneReportCopies(const fs::path& reports) {
    if (!fs::is_directory(reports) || IsLinkedPath(reports)) return;
    static const std::regex uuid("[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}");
    const auto cutoff=fs::file_time_type::clock::now()-std::chrono::days(7);
    for (const auto& entry:fs::directory_iterator(reports)) {
        if (IsLinkedPath(entry.path()) || !entry.is_directory() ||
            !std::regex_match(Utf8(entry.path().filename()),uuid) || entry.last_write_time()>cutoff) continue;
        bool owned=true;
        for (const auto& child:fs::recursive_directory_iterator(entry.path())) {
            const auto relative=child.path().lexically_relative(entry.path());
            if (IsLinkedPath(child.path()) || (*relative.begin()!="files" && relative!="report.zip") ||
                child.last_write_time()>cutoff) { owned=false;break; }
        }
        if (owned) { std::error_code ec; fs::remove_all(entry.path(),ec); }
    }
}
#endif
}
void PruneLogs(const fs::path& root) noexcept {
    try {
        const auto logs=DataChild(root,"logs");
        if (IsLinkedPath(root/"logs") || !fs::is_directory(logs)) return;
        if (IsLinkedPath(root/"user-data") || IsLinkedPath(root/"user-data/reports")) return;
        const auto reports=DataChild(root,"user-data/reports");
        const auto ini=Ini::Load(ConfigPath(root));
        for (const auto& game : LauncherCatalogue()) {
            const auto data=Resolve(root,ini.DataDirectory(game));
            auto overlaps = [&](const fs::path& input) {
                return Within(input,logs) || Within(logs,input) || Within(input,reports) || Within(reports,input);
            };
            if (overlaps(data)) return;
            const auto content=ini.ContentDirectory(game,data);
            if (!content.empty() && overlaps(Resolve(root,content))) return;
        }
        LogAccess access(logs,true);
        GameSession idle(root);
        std::vector<Run> runs;
        uintmax_t total{};
        for (const auto& game:LauncherCatalogue()) {
            const auto directory=logs/game.id;
            if (IsLinkedPath(directory) || !fs::is_directory(directory)) continue;
            for (const auto& entry:fs::directory_iterator(directory)) {
                Run run;
                if (Inspect(entry,run)) { total+=run.bytes; runs.push_back(std::move(run)); }
            }
        }
        std::ranges::sort(runs,std::greater{},&Run::modified);
        std::set<fs::path> latest, latestFailure;
        for (auto& run:runs) {
            const auto game=run.path.parent_path();
            run.keep=latest.insert(game).second;
            if (run.failure && latestFailure.insert(game).second) run.keep=true;
        }
        auto count=runs.size();
        for (auto it=runs.rbegin();it!=runs.rend() && (count>30 || total>(512ull<<20));++it) {
            if (it->keep) continue;
            std::error_code ec;
            fs::remove_all(it->path,ec);
            if (!ec) { total-=it->bytes; --count; }
        }
#ifdef _WIN32
        PruneReportCopies(reports);
#endif
    } catch (const std::exception&) { /* Busy games, archives and read-only installs can retry next launch. */ }
}
}
