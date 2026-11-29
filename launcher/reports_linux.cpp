#include "launcher/reports_linux.h"
#include "launcher/arcade_recomp.h"
#include "common/community/curl_transfer.h"
#include <QUrl>
#include <QUuid>
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>

namespace cave::launcher::reports {
namespace {
constexpr size_t MaxText = 128u << 20, MaxArchive = 32u << 20;
constexpr unsigned MaxFiles = 250;
std::string Endpoint(const fs::path& root) {
    return ResolveSharedSettings(Ini::Load(ConfigPath(root))).endpoint;
}

size_t Receive(char* data, size_t size, size_t count, void* context) noexcept {
    auto& response = *static_cast<std::string*>(context);
    if (size && count > (16384 - response.size()) / size) return 0;
    try { response.append(data, size*count); return size*count; }
    catch (...) { return 0; }
}
class ReportClient {
public:
    ReportClient(std::string endpoint, std::string_view route) {
        while (endpoint.ends_with('/')) endpoint.pop_back();
        const auto url = QUrl::fromEncoded(QByteArray::fromStdString(endpoint), QUrl::StrictMode);
        if (!url.isValid() || url.host().isEmpty() || url.hasQuery() || url.hasFragment() ||
            !url.userInfo().isEmpty() || (url.scheme() != "https" && !(url.scheme() == "http" &&
            (url.host() == "127.0.0.1" || url.host() == "localhost"))))
            throw std::runtime_error("Invalid report server address");
        base_ = url.toEncoded().toStdString() + std::string(route);
        if (!community::InitializeCurl()) throw std::runtime_error("Cannot initialize report connection");
        easy_.reset(curl_easy_init());
        if (!easy_) throw std::bad_alloc();
    }
    Json Request(const char* method, const std::string& suffix, const char* type, std::string_view body,
                 unsigned expected, std::string_view token, const std::atomic_bool& cancel) {
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(nullptr, curl_slist_free_all);
        const auto add = [&](const std::string& value) {
            auto* result = curl_slist_append(headers.get(), value.c_str());
            if (!result) throw std::bad_alloc();
            headers.release();
            headers.reset(result);
        };
        if (*type) add(std::string("Content-Type: ") + type);
        if (!token.empty()) add("Authorization: Bearer " + std::string(token));
        add("Expect:");
        std::string response;
        const auto url = base_ + suffix;
        curl_easy_reset(easy_.get());
        const auto set = [&](CURLoption key, auto value) {
            if (curl_easy_setopt(easy_.get(),key,value) != CURLE_OK)
                throw std::runtime_error("Cannot configure report request");
        };
        set(CURLOPT_URL, url.c_str());
        set(CURLOPT_NOSIGNAL, 1L);
        set(CURLOPT_CONNECTTIMEOUT, 5L);
        set(CURLOPT_TIMEOUT, token.empty() ? 30L : 120L);
        set(CURLOPT_USERAGENT, "EVAC-PC-LABEL-reports/1");
        set(CURLOPT_CUSTOMREQUEST, method);
        set(CURLOPT_HTTPHEADER, headers.get());
        set(CURLOPT_POSTFIELDS, body.empty() ? "" : body.data());
        set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
        set(CURLOPT_WRITEFUNCTION, &Receive);
        set(CURLOPT_WRITEDATA, &response);
        const auto result = community::PerformCurlTransfer(easy_.get(), cancel);
        if (result != CURLE_OK) throw RequestError(curl_easy_strerror(result), true);
        long status{};
        curl_easy_getinfo(easy_.get(), CURLINFO_RESPONSE_CODE, &status);
        if (status != expected) throw RequestError("Upload failed (HTTP " + std::to_string(status) + ")",
                                                   status == 429 || status >= 500);
        return Json::parse(response);
    }
private:
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> easy_{nullptr,curl_easy_cleanup};
    std::string base_;
};

bool TextLog(const fs::path& path) {
    constexpr std::array extensions{".log", ".txt", ".json", ".jsonl", ".ini", ".csv"};
    return std::ranges::find(extensions, path.extension().string()) != extensions.end();
}
bool SessionEntry(const fs::directory_entry& e) {
    const auto status = e.symlink_status();
    const auto name = e.path().filename().string();
    if (fs::is_directory(status)) return name.starts_with("run-") || name.starts_with("startup-error-");
    return fs::is_regular_file(status) && name.starts_with("ps4-") && name.ends_with(".log");
}

// miniz writes ZIP members sequentially. Bound the compressed data as it is produced.
class Archive {
public:
    Archive() {
        zip_.m_pIO_opaque = this;
        zip_.m_pWrite = [](void* ctx, mz_uint64 offset, const void* data, size_t length) -> size_t {
            auto& out = static_cast<Archive*>(ctx)->output_;
            if (offset != out.size() || length > MaxArchive-out.size()) return 0;
            try { out.append(static_cast<const char*>(data),length); return length; }
            catch (...) { return 0; }
        };
        if (!mz_zip_writer_init(&zip_,0)) throw std::runtime_error("Cannot create log archive");
    }
    ~Archive() { mz_zip_writer_end(&zip_); }
    void File(const fs::path& root, const fs::path& file, const std::string& name) {
        if (!Within(fs::canonical(file),root) || name.find_first_of("\\:") != name.npos)
            throw std::runtime_error("Invalid log path");
        const int fd = open(file.c_str(),O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
        if (fd == -1) throw std::runtime_error("Cannot read log file: "+name);
        std::unique_ptr<FILE,decltype(&fclose)> stream(fdopen(fd,"rb"),fclose);
        if (!stream) { close(fd); throw std::runtime_error("Cannot read log file: "+name); }
        struct stat info{};
        if (fstat(fd,&info) || !S_ISREG(info.st_mode) || info.st_size < 0 ||
            !Within(fs::canonical("/proc/self/fd/"+std::to_string(fd)),root))
            throw std::runtime_error("Invalid log file: "+name);
        if (++files > MaxFiles || static_cast<uint64_t>(info.st_size) > MaxText-bytes)
            throw std::runtime_error("Log session exceeds 128 MiB or 250 text files");
        bytes += info.st_size;
        Check(mz_zip_writer_add_cfile(&zip_,name.c_str(),stream.get(),info.st_size,nullptr,nullptr,0,
                                      MZ_DEFAULT_COMPRESSION,nullptr,0,nullptr,0));
    }
    std::string Finish(const Json& metadata) {
        const auto text=metadata.dump();
        Check(mz_zip_writer_add_mem(&zip_,"report.json",text.data(),text.size(),MZ_DEFAULT_COMPRESSION));
        Check(mz_zip_writer_finalize_archive(&zip_));
        return std::move(output_);
    }
    unsigned files{};
    size_t bytes{};
private:
    void Check(bool ok) { if (!ok) throw std::runtime_error("Cannot package logs within the 32 MiB ZIP limit"); }
    mz_zip_archive zip_{};
    std::string output_;
};
}

std::vector<LogSession> RecentSessions(const fs::path& root) {
    std::vector<LogSession> sessions;
    const auto logs = DataChild(root,"logs");
    if (IsLinkedPath(root/"logs") || !fs::is_directory(logs)) return sessions;
    const auto ini = Ini::Load(ConfigPath(root));
    for (const auto& game : LauncherCatalogue()) {
        const auto data = Resolve(root,ini.DataDirectory(game));
        if (Within(logs,data) || Within(data,logs)) throw std::runtime_error("Log folder overlaps game data");
    }
    for (const auto& game : LauncherCatalogue()) {
        const auto dir=logs/game.id;
        if (IsLinkedPath(dir) || !fs::is_directory(dir)) continue;
        for (const auto& entry : fs::directory_iterator(dir))
            if (SessionEntry(entry)) sessions.push_back({std::string(game.id),entry.path(),entry.last_write_time()});
    }
    std::ranges::sort(sessions, std::greater{}, &LogSession::modified);
    if (sessions.size()>30) sessions.resize(30);
    return sessions;
}
void RecordLaunchFailure(const fs::path& root,std::string_view game,std::string_view error) {
    FindLauncherGame(game);
    const auto base=DataChild(root,"logs/"+std::string(game));
    fs::create_directories(base);
    auto path=(base/"startup-error-XXXXXX").string();
    if (!mkdtemp(path.data())) throw std::runtime_error("Cannot create log session");
    std::ofstream output;
    output.exceptions(std::ios::failbit|std::ios::badbit);
    output.open(fs::path(path)/"startup-error.txt",std::ios::binary);
    output << error << '\n';
}
std::string SendLog(const fs::path& root,const LogSession& session,std::string_view note) {
    if (note.size()>8000 || !ValidUtf8(note)) throw std::runtime_error("Message is too long");
    const auto sessions=RecentSessions(root);
    if (!std::ranges::any_of(sessions,[&](const auto& s){return s.path==session.path && s.game==session.game;}))
        throw std::runtime_error("The selected log session is no longer available");
    Archive archive;
    if (fs::is_regular_file(fs::symlink_status(session.path))) {
        archive.File(session.path.parent_path(),session.path,"logs/"+session.path.filename().string());
    } else {
        for (auto it=fs::recursive_directory_iterator(session.path);it!=fs::recursive_directory_iterator();++it) {
            if (it.depth()>=3) it.disable_recursion_pending();
            if (fs::is_regular_file(it->symlink_status()) && TextLog(it->path()))
                archive.File(session.path,it->path(),"logs/"+it->path().lexically_relative(session.path).string());
        }
    }
    if (!archive.files) throw std::runtime_error("This session has no text logs");
    auto name=session.path.filename().string();
    if (!name.starts_with("run-")) name="run-"+name;
    const auto settings=ResolveSharedSettings(Ini::Load(ConfigPath(root)));
    const auto body=archive.Finish({{"schema",1},{"game",session.game},{"run",name},{"platform","linux"},
                                    {"nickname",settings.nickname},{"message",note},{"version",EVAC_PACKAGE_VERSION},
                                    {"files",archive.files},{"bytes",archive.bytes}});
    ReportClient client(settings.endpoint,"/reports");
    return Receipt(client.Request("POST","","application/zip",body,201,{},std::atomic_bool{false}));
}
LinuxFileUpload::LinuxFileUpload(const fs::path& root,std::string_view game,const fs::path& file,std::string_view note)
    :FileTransfer(file,FindLauncherGame(game).id,note,EVAC_PACKAGE_VERSION),endpoint_(Endpoint(root)),
     token_(QUuid::createUuid().toString(QUuid::Id128).toStdString()) {}
std::string LinuxFileUpload::Send(const std::atomic_bool& cancel,const UploadProgress& progress) {
    ReportClient client(endpoint_,"/file-reports");
    const std::atomic_bool neverCancel{false};
    return Run(cancel,progress,[&](const char* method,const std::string& suffix,const char* type,
                                   std::string_view body,unsigned expected) {
        // Once completion starts, receive its receipt even if Cancel was pressed in flight.
        const bool finishing = suffix == "/complete" || std::string_view(method) == "DELETE";
        return client.Request(method,suffix,type,body,expected,token_,finishing ? neverCancel : cancel);
    });
}
}
