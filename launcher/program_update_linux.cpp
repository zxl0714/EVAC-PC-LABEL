#include "launcher/linux_update.h"
#include "launcher/arcade_recomp.h"
#include "common/launch.h"
#include "common/paths.h"
#include "common/settings.h"
#include <QSaveFile>
#include <archive.h>
#include <archive_entry.h>
#include <nlohmann/json.hpp>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fstream>
#include <map>
#include <set>

namespace cave::launcher::update {
namespace {
using Json=nlohmann::json;
constexpr uint64_t MaxExpanded=4ull<<30;
constexpr size_t MaxEntries=4096;
constexpr auto ManifestName="release.json";
constexpr auto JournalName="pending-linux.json";
constexpr auto TransactionName="linux-transaction";
void Require(bool condition,const std::string& message) {
    if(!condition) throw std::runtime_error(message);
}
bool PlainName(std::string_view name) {
    return !name.empty() && name!="." && name!=".." && name.find_first_of("/\\:\r\n\t")==name.npos &&
           name.find('\0')==name.npos;
}
void CheckName(const fs::path& path) {
    Require(!path.empty() && !path.is_absolute() && path.string().size()<4096,"Invalid release path");
    for(const auto& component:path) Require(PlainName(component.string()),"Invalid release path component");
}
bool Managed(const fs::path& path) {
    CheckName(path);
    const auto top=path.begin()->string(), name=path.filename().string();
    const auto parts=std::distance(path.begin(),path.end());
    if(parts==1) return top=="EVAC PC LABEL" || top=="evac-pc-label" || top=="README.txt" ||
                        top=="qt.conf" || top==ManifestName;
    if(top=="external") return parts==3 && name=="EVAC-Setup.txt";
    if(top=="game-data") return name=="README.txt" && (parts==3 || (parts==4 && path.parent_path().filename()=="x-arrange"));
    return top=="runtime" || top=="share" || top=="licenses" || top=="tools";
}
fs::path Target(const fs::path& base,const fs::path& name) {
    Require(Managed(name),"Unexpected release file: "+name.string());
    auto parent=base;
    for(const auto& component:name.parent_path()) {
        parent/=component;
        Require(!IsLinkedPath(parent) && (!fs::exists(parent) || fs::is_directory(parent)),"Invalid update directory: "+parent.string());
    }
    return base/name;
}
Json Read(const fs::path& path) {
    Require(!IsLinkedPath(path) && fs::is_regular_file(path) && fs::file_size(path)<4*1024*1024,"Invalid update metadata: "+path.string());
    std::ifstream input(path,std::ios::binary);
    return Json::parse(input);
}
void Write(const fs::path& path,const Json& value) {
    const auto text=value.dump();
    QSaveFile file(QString::fromStdString(path.string()));
    Require(file.open(QIODevice::WriteOnly) && file.write(text.data(),text.size())==qint64(text.size()) && file.commit(),"Cannot save update journal");
}
Json Fingerprint(const fs::path& path) {
    const auto state=fs::symlink_status(path);
    if(!fs::exists(state)) return nullptr;
    if(fs::is_symlink(state)) {
        const auto link=fs::read_symlink(path).string();
        Require(PlainName(link),"Unexpected link target: "+path.string());
        return {{"link",link}};
    }
    Require(fs::is_regular_file(state),"Unexpected update destination: "+path.string());
    return {{"bytes",fs::file_size(path)},{"sha256",Sha256(path)},
            {"executable",(state.permissions()&(fs::perms::owner_exec|fs::perms::group_exec|fs::perms::others_exec))!=fs::perms::none}};
}
using Files=std::map<fs::path,Json>;
struct Manifest {std::string version; Files files;};
Manifest Package(const fs::path& root) {
    const auto json=Read(root/ManifestName);
    Require(json.at("schema")==1 && json.at("platform")=="linux-x64" && json.at("edition")=="full","Expected a full Linux release");
    Manifest result{json.at("version").get<std::string>(),{}};
    const auto& files=json.at("files");
    Require(ParseVersion(result.version) && files.is_array() && files.size()<=MaxEntries,"Invalid release manifest");
    for(auto item:files) {
        const fs::path name=item.at("path").get<std::string>();
        Require(name!=ManifestName && Managed(name),"Unmanaged file in release manifest");
        item.erase("path");
        if(item.contains("link")) Require(item.size()==1 && PlainName(item.at("link").get<std::string>()),"Invalid release link");
        else Require(item.size()==3 && item.at("bytes").is_number_unsigned() && item.at("executable").is_boolean() &&
                     ValidSha256(item.at("sha256").get<std::string>()),"Invalid release file hash");
        Require(result.files.emplace(name,std::move(item)).second,"Duplicate release file");
    }
    Require(result.files.contains("EVAC PC LABEL") && result.files.at("EVAC PC LABEL").value("executable",false) &&
            result.files.contains("runtime/included-games.txt"),"Missing Linux launcher or game list");
    for(const auto& [name,file]:result.files) {
        if(!file.contains("link")) continue;
        const auto target=result.files.find(name.parent_path()/file.at("link").get<std::string>());
        Require(target!=result.files.end() && !target->second.contains("link"),"Release link must refer to a packaged file");
    }
    result.files.emplace(ManifestName,Fingerprint(root/ManifestName));
    return result;
}
void Extract(const fs::path& archivePath,const fs::path& destination) {
    using Reader=std::unique_ptr<archive,decltype(&archive_read_free)>;
    Reader reader(archive_read_new(),archive_read_free);
    if(!reader) throw std::bad_alloc();
    auto* ar=reader.get();
    auto check=[&](int code){if(code!=ARCHIVE_OK) throw std::runtime_error(archive_error_string(ar)?archive_error_string(ar):"Invalid Linux package");};
    check(archive_read_support_filter_gzip(ar));
    check(archive_read_support_format_tar(ar));
    check(archive_read_open_filename(ar,archivePath.c_str(),128*1024));
    fs::create_directories(destination);
    std::set<fs::path> names;
    uint64_t total{};
    for(;;) {
        archive_entry* entry{};
        const int status=archive_read_next_header(ar,&entry);
        if(status==ARCHIVE_EOF) break;
        check(status);
        Require(archive_entry_pathname(entry)!=nullptr,"Missing release path");
        const fs::path name=archive_entry_pathname(entry);
        if(archive_entry_filetype(entry)==AE_IFDIR) continue; // Parents are created from actual managed files.
        const auto path=Target(destination,name);
        Require(names.size()<MaxEntries+1 && names.insert(name).second && !archive_entry_hardlink(entry),"Invalid or duplicate archive member");
        fs::create_directories(path.parent_path());
        if(archive_entry_filetype(entry)==AE_IFLNK) {
            const auto* link=archive_entry_symlink(entry);
            Require(link && PlainName(link),"Invalid archive link");
            fs::create_symlink(link,path);
            continue;
        }
        const auto bytes=archive_entry_size(entry);
        Require(archive_entry_filetype(entry)==AE_IFREG && bytes>=0 && uint64_t(bytes)<=MaxExpanded-total,"Invalid or oversized archive member");
        total+=uint64_t(bytes);
        const int fd=open(path.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
        Require(fd>=0,"Cannot stage "+name.string());
        const int extracted=archive_read_data_into_fd(ar,fd);
        const bool okay=fchmod(fd,(archive_entry_perm(entry)&0111)?0755:0644)==0;
        const int closed=close(fd);
        check(extracted);
        Require(okay && closed==0 && fs::file_size(path)==uint64_t(bytes),"Incomplete staged file");
    }
    const auto manifest=Package(destination);
    Require(names.size()==manifest.files.size(),"Unexpected files in Linux package");
    for(const auto& [name,file]:manifest.files)
        Require(names.contains(name) && Fingerprint(Target(destination,name))==file,"Release file verification failed: "+name.string());
}
std::vector<fs::path> DataRoots(const fs::path& root) {
    std::vector<fs::path> result;
    const auto ini=Ini::Load(ConfigPath(root));
    for(const auto& game:LauncherCatalogue()) {
        const auto data=Resolve(root,ini.DataDirectory(game));
        result.push_back(data);
        const auto content=ini.ContentDirectory(game,data);
        if(!content.empty()) result.push_back(Resolve(root,content));
    }
    return result;
}
void ProtectData(const fs::path& root,const fs::path& name,const std::vector<fs::path>& roots) {
    const auto target=root/name;
    for(const auto& data:roots) {
        if(*name.begin()=="game-data" && data==root/"game-data" / *std::next(name.begin())) continue;
        Require(!Within(target,data) && !Within(data,target),"Update overlaps configured game data: "+target.string());
    }
}
fs::path Transaction(const fs::path& storage) {
    const auto path=storage/TransactionName;
    Require(!IsLinkedPath(path),"Invalid update transaction directory");
    return path;
}
void CopyForBackup(const fs::path& source,const fs::path& target) {
    fs::create_directories(target.parent_path());
    if(IsLinkedPath(source)) fs::copy_symlink(source,target);
    else fs::copy_file(source,target);
}
void Rollback(const fs::path& root,const fs::path& storage) {
    const auto txn=Transaction(storage), backup=txn/"backup";
    Require(!IsLinkedPath(backup),"Invalid update backup");
    const auto journal=Read(storage/JournalName);
    const auto& files=journal.at("files");
    Require(journal.at("schema")==1 && files.is_array() && files.size()<=MaxEntries*2+1,"Invalid update journal");
    const auto data=DataRoots(root);
    for(auto it=files.rbegin();it!=files.rend();++it) {
        const fs::path name=it->at("name").get<std::string>();
        const auto target=Target(root,name);
        ProtectData(root,name,data);
        const auto current=Fingerprint(target);
        if(current==it->at("before")) continue;
        Require(current==it->at("after"),"A file changed after the interrupted update: "+name.string());
        if(it->at("before").is_null()) fs::remove(target);
        else {
            const auto saved=Target(backup,name);
            Require(Fingerprint(saved)==it->at("before"),"Update backup changed: "+name.string());
            fs::rename(saved,target);
        }
    }
    fs::remove(storage/JournalName);
    fs::remove_all(txn);
}
}

bool PackagedInstallation(const fs::path& root,std::string_view version) noexcept {
    try {return Package(root).version==version;} catch(...) {return false;}
}
void RecoverProgram(const fs::path& root) {
    // Ordinary CLI starts must work even when no update cache has ever been created.
    if(!fs::exists(root/"user-data/updates"/JournalName)) return;
    GameSession lock(root);
    const auto storage=UpdateStorage(root);
    if(fs::exists(storage/JournalName)) Rollback(root,storage);
}
void InstallProgram(const fs::path& root,const Release& release) {
    GameSession lock(root);
    const auto path=ArchivePath(root,release), storage=path.parent_path(), txn=Transaction(storage);
    Require(!fs::exists(storage/JournalName),"Recover the interrupted update first");
    const auto old=Package(root);
    Require(Newer(old.version,release),"Update must be newer than the installed version");
    Require(!IsLinkedPath(path) && fs::is_regular_file(path) && fs::file_size(path)==release.program->bytes &&
            Sha256(path)==release.program->sha256,"Linux package SHA-256 mismatch");
    fs::remove_all(txn);
    const auto incoming=txn/"incoming", backup=txn/"backup";
    Extract(path,incoming);
    const auto next=Package(incoming);
    Require(ParseVersion(next.version)==ParseVersion(release.tag),"Linux package version mismatch");
    const auto data=DataRoots(root);
    auto changes=Json::array();
    auto plan=[&](const fs::path& name,const Json& after) {
        const auto target=Target(root,name);
        ProtectData(root,name,data);
        const auto before=Fingerprint(target);
        if(before==after) return;
        if(!before.is_null()) {
            Require(old.files.contains(name),"Update would overwrite an unowned file: "+name.string());
            if(after.is_null() && before!=old.files.at(name)) return; // Preserve a locally edited retired file.
            const auto saved=Target(backup,name);
            CopyForBackup(target,saved);
            Require(Fingerprint(saved)==before,"File changed while preparing update: "+name.string());
        }
        changes.push_back({{"name",name.string()},{"before",before},{"after",after}});
    };
    // Install new dependencies before the executable that loads them.
    constexpr auto launcherName="EVAC PC LABEL";
    for(const auto& [name,file]:next.files) {
        if(name!=ManifestName && name!=launcherName) plan(name,file);
    }
    plan(launcherName,next.files.at(launcherName));
    for(const auto& [name,file]:old.files) if(!next.files.contains(name)) plan(name,nullptr);
    plan(ManifestName,next.files.at(ManifestName));
    Write(storage/JournalName,{{"schema",1},{"files",changes}});
    try {
        for(const auto& entry:changes) {
            const fs::path name=entry.at("name").get<std::string>();
            const auto target=Target(root,name);
            Require(Fingerprint(target)==entry.at("before"),"Installed file changed during update: "+name.string());
            if(entry.at("after").is_null()) fs::remove(target);
            else {fs::create_directories(target.parent_path());fs::rename(Target(incoming,name),target);}
        }
        fs::remove(storage/JournalName);
    } catch(...) {Rollback(root,storage);throw;}
    std::error_code ignored;
    fs::remove_all(txn,ignored);
    fs::remove(path,ignored);
}
}
