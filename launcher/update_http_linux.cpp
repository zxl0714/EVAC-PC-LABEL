#include "launcher/linux_update.h"
#include "common/catalogue.h"
#include "common/community/curl_transfer.h"
#include "common/paths.h"
#include <QBuffer>
#include <QSaveFile>
#include <QUrl>
#include <memory>

namespace cave::launcher::update {
namespace {
struct Output {
    QIODevice& device;
    uint64_t limit;
    uint64_t written{};
    CURL* curl{};
};
size_t Receive(char* data,size_t size,size_t count,void* opaque) noexcept {
    auto& out=*static_cast<Output*>(opaque);
    long status{};
    curl_easy_getinfo(out.curl,CURLINFO_RESPONSE_CODE,&status);
    if(status!=200) return size*count;
    if(size && count>(out.limit-out.written)/size) return 0;
    const auto bytes=size*count;
    if(out.device.write(data,qint64(bytes))!=qint64(bytes)) return 0;
    out.written+=bytes;
    return bytes;
}
bool AssetHost(const QUrl& url) {
    return url.scheme()=="https" && url.userInfo().isEmpty() && url.port(443)==443 &&
           (url.host()=="github.com" || url.host()=="release-assets.githubusercontent.com" ||
            url.host()=="objects.githubusercontent.com");
}
void Get(std::string url,QIODevice& device,uint64_t limit,bool asset) {
    if(!community::InitializeCurl()) throw std::runtime_error("Cannot initialize update connection");
    std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> curl(curl_easy_init(),curl_easy_cleanup);
    if(!curl) throw std::bad_alloc();
    auto set=[&](CURLoption key,auto value) {
        if(curl_easy_setopt(curl.get(),key,value)!=CURLE_OK) throw std::runtime_error("Cannot configure update request");
    };
    Output output{device,limit,0,curl.get()};
    set(CURLOPT_USERAGENT,"EVAC-PC-LABEL-update/1");
    set(CURLOPT_NOSIGNAL,1L);
    set(CURLOPT_CONNECTTIMEOUT,5L);
    set(CURLOPT_TIMEOUT,asset ? 900L : 8L);
    set(CURLOPT_LOW_SPEED_LIMIT,1L);
    set(CURLOPT_LOW_SPEED_TIME,30L);
    set(CURLOPT_WRITEFUNCTION,&Receive);
    set(CURLOPT_WRITEDATA,&output);
    for(int redirects=0;redirects<=5;++redirects) {
        if(asset && !AssetHost(QUrl::fromEncoded(QByteArray::fromStdString(url),QUrl::StrictMode)))
            throw std::runtime_error("Unexpected release download host");
        set(CURLOPT_URL,url.c_str());
        const auto error=community::PerformCurlTransfer(curl.get(),std::atomic_bool{false});
        if(error!=CURLE_OK) throw std::runtime_error(curl_easy_strerror(error));
        long status{};
        curl_easy_getinfo(curl.get(),CURLINFO_RESPONSE_CODE,&status);
        if(status==200) return;
        char* next{};
        curl_easy_getinfo(curl.get(),CURLINFO_REDIRECT_URL,&next);
        if(!asset || status<300 || status>=400 || !next) throw std::runtime_error("GitHub HTTP "+std::to_string(status));
        url=next;
    }
    throw std::runtime_error("Too many release redirects");
}
}
std::string GithubLatest(const std::string& repository) {
    QBuffer response;
    response.open(QIODevice::WriteOnly);
    Get("https://api.github.com/repos/"+repository+"/releases/latest",response,128*1024,false);
    return response.data().toStdString();
}
void DownloadProvider(const ProgramAsset& asset,const fs::path& path) {
    QSaveFile received(QString::fromStdString(path.string()));
    if(!received.open(QIODevice::WriteOnly))throw std::runtime_error("Cannot create provider download");
    Get(asset.url,received,asset.bytes,true);
    if(!received.commit())throw std::runtime_error("Incomplete provider download");
}
Result Fetch() {
    try {
        QBuffer response;
        response.open(QIODevice::WriteOnly);
        Get(std::string(kApi),response,128*1024,false);
        return {true,ParseRelease(response.data().toStdString()),{}};
    } catch(const std::exception& e) {return {false,{},e.what()};}
}
fs::path ArchivePath(const fs::path& root,const Release& release) {
    if(!TrustedProgram(release)) throw std::runtime_error("Invalid Linux release asset");
    return UpdateStorage(root)/("EVAC-PC-LABEL-"+release.tag+"-linux-x64.tar.gz");
}
void DownloadProgram(const fs::path& root,const Release& release) {
    const auto path=ArchivePath(root,release);
    const auto& asset=*release.program;
    fs::create_directories(path.parent_path());
    if(IsLinkedPath(path)) throw std::runtime_error("Invalid update download path");
    if(fs::is_regular_file(path) && fs::file_size(path)==asset.bytes && Sha256(path)==asset.sha256) return;
    QSaveFile received(QString::fromStdString(path.string()));
    if(!received.open(QIODevice::WriteOnly)) throw std::runtime_error("Cannot create update download");
    Get(asset.url,received,asset.bytes,true);
    if(received.size()!=qint64(asset.bytes) || !received.commit()) throw std::runtime_error("Incomplete update download");
    if(Sha256(path)!=asset.sha256) {
        fs::remove(path);
        throw std::runtime_error("Linux package SHA-256 mismatch");
    }
}
}
