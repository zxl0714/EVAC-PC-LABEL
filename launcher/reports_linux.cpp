#include "launcher/log_retention.h"
#include "launcher/reports_linux.h"
#include "launcher/arcade_recomp.h"
#include "common/community/curl_transfer.h"
#include <QUrl>
#include <QUuid>
#include "launcher/log_archive.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>

namespace cave::launcher::reports {
namespace {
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

bool SessionEntry(const fs::directory_entry& e) {
    const auto status = e.symlink_status();
    const auto name = e.path().filename().string();
    if (fs::is_directory(status)) return name.starts_with("run-") || name.starts_with("startup-error-");
    return fs::is_regular_file(status) && name.starts_with("ps4-") && name.ends_with(".log");
}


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
std::string SendMessageOnly(const fs::path& root,std::string_view game,const fs::path& text,std::string_view message) {
    if(message.empty() || message.size()>8000 || !ValidUtf8(message))throw std::runtime_error("Invalid feedback");
    const auto settings=ResolveSharedSettings(Ini::Load(ConfigPath(root)));
    const auto body=BuildLogArchive(text, {{"schema",1},{"game",game},{"run","run-feedback"},
        {"nickname",settings.nickname},{"message",message},{"version",EVAC_PACKAGE_VERSION},{"platform","linux"},});
    ReportClient client(settings.endpoint,"/reports");
    return Receipt(client.Request("POST","","application/zip",body,201,{},std::atomic_bool{false}));
}

std::string SendLog(const fs::path& root,const LogSession& session,std::string_view note) {
    if (note.size()>8000 || !ValidUtf8(note)) throw std::runtime_error("Message is too long");
    LogAccess access(DataChild(root,"logs"),false);
    const auto sessions=RecentSessions(root);
    if (!std::ranges::any_of(sessions,[&](const auto& s){return s.path==session.path && s.game==session.game;}))
        throw std::runtime_error("The selected log session is no longer available");
    auto name=session.path.filename().string();
    if (!name.starts_with("run-")) name="run-"+name;
    const auto settings=ResolveSharedSettings(Ini::Load(ConfigPath(root)));
    const auto body=BuildLogArchive(session.path, {{"schema",1},{"game",session.game},{"run",name},{"platform","linux"},
                                    {"nickname",settings.nickname},{"message",note},{"version",EVAC_PACKAGE_VERSION}});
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
