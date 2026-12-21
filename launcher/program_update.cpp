#include "launcher/program_update.h"
#include "launcher/arcade_recomp.h"
#include "launcher/single_instance.h"
#include "common/catalogue.h"
#include "common/config_update.h"
#include "common/launch.h"
#include "common/paths.h"
#include "common/settings.h"
#include <Windows.h>
#include <winhttp.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <set>

namespace cave::launcher::update {
namespace {
using Json=nlohmann::json;
constexpr auto kLauncher="EVAC PC LABEL.exe";
constexpr auto kManifest="release.json";
constexpr auto kSums="SHA256SUMS.txt";
constexpr auto kJournal="pending.json";
constexpr size_t kMetadataLimit=2*1024*1024,kFileLimit=4096;
constexpr uint64_t kExpandedLimit=4ull*1024*1024*1024;

struct Handle {
  HANDLE value{};
  ~Handle(){if(value && value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
struct HttpHandle {
  HINTERNET value{};
  explicit HttpHandle(HINTERNET input):value(input){if(!value)throw std::runtime_error("Cannot open GitHub download");}
  ~HttpHandle(){WinHttpCloseHandle(value);}
};
void Require(bool okay,const char* message) {
  if(!okay)throw std::runtime_error(message);
}
void Move(const fs::path& from,const fs::path& to) {
  if(!MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
    throw std::runtime_error("Cannot replace "+Utf8(to.filename())+" (Windows "+std::to_string(GetLastError())+")");
}
std::string Lower(std::string value) {
  for(auto& c:value)if(c>='A' && c<='Z')c=char(c-'A'+'a');
  return value;
}
bool SafePart(std::string_view part) {
  if(part.empty() || part.back()==' ' || part.back()=='.' ||
     part.find_first_of("\\:\"<>|?*")!=part.npos ||
     std::ranges::any_of(part,[](unsigned char c){return c<32 || c==127;}))return false;
  const auto base=Lower(std::string(part.substr(0,part.find('.'))));
  if(base=="con" || base=="prn" || base=="aux" || base=="nul" || base=="conin$" || base=="conout$")return false;
  if(base.starts_with("com") || base.starts_with("lpt")) {
    const auto suffix=std::string_view(base).substr(3);
    if((suffix.size()==1 && suffix.front()>='0' && suffix.front()<='9') ||
       suffix=="\xc2\xb9" || suffix=="\xc2\xb2" || suffix=="\xc2\xb3")return false;
  }
  return true;
}
fs::path LocalPath(const fs::path& base,std::string_view relative) {
  Require(!relative.empty() && relative.size()<=350,"Invalid update file path");
  auto path=base;
  for(;;) {
    const auto slash=relative.find('/');
    const auto part=relative.substr(0,slash);
    Require(SafePart(part),"Invalid update path component");
    path/=FromUtf8(part);
    const auto flags=GetFileAttributesW(path.c_str());
    if(flags!=INVALID_FILE_ATTRIBUTES)Require(!(flags&FILE_ATTRIBUTE_REPARSE_POINT),"Update path contains a link");
    if(slash==relative.npos)break;
    if(flags!=INVALID_FILE_ATTRIBUTES)Require(flags&FILE_ATTRIBUTE_DIRECTORY,"Update parent is not a directory");
    relative.remove_prefix(slash+1);
  }
  return path;
}
std::optional<fs::path> GameGuideRoot(std::string_view name) {
  constexpr std::string_view prefix="game-data/";
  const auto path=Lower(std::string(name));
  if(!path.starts_with(prefix) || !path.ends_with("/readme.txt"))return {};
  const auto end=path.find('/',prefix.size());
  if(end==path.npos || end==prefix.size())return {};
  return FromUtf8(name.substr(0,end));
}
bool Managed(std::string_view name,std::string_view role) {
  if(role!="runtime" && role!="redist" && role!="documentation" && role!="license" && role!="config")return false;
  const auto top=Lower(std::string(name.substr(0,name.find('/'))));
  if(top=="game-data")return role=="documentation" && GameGuideRoot(name).has_value();
  if(top=="user-data" || top=="backups" || top=="prepared" || top=="cache" || top=="logs" || top=="source" ||
     top=="config.ini" || top=="release.json" || top=="sha256sums.txt")return false;
  if(top=="evac pc label.exe")return name==kLauncher && role=="runtime";
  return true;
}
// Windows compares path names case-insensitively, including non-ASCII names.
struct PathNameLess {
  bool operator()(const std::wstring& a,const std::wstring& b) const {
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;
  }
};
Json ReadJson(const fs::path& path) {
  Require(fs::is_regular_file(path) && fs::file_size(path)<=kMetadataLimit,"Invalid update metadata file");
  std::ifstream input(path,std::ios::binary);
  Require(bool(input),"Cannot read update metadata");
  return Json::parse(input);
}
void WriteJournal(const fs::path& path,const Json& value) {
  const auto text=value.dump();
  Require(text.size()<=kMetadataLimit,"Update journal exceeds its size limit");
  const auto temporary=LocalPath(path.parent_path(),"pending.tmp");
  Handle file{CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr)};
  Require(file.value!=INVALID_HANDLE_VALUE,"Cannot create update journal");
  DWORD written{};
  Require(WriteFile(file.value,text.data(),DWORD(text.size()),&written,nullptr) &&
          written==text.size() && FlushFileBuffers(file.value),"Cannot write update journal");
  CloseHandle(file.value);file.value=nullptr;
  Move(temporary,path);
}
struct PackageFile {std::string name,sha256,role;uint64_t bytes{};};
struct Manifest {std::string version;std::vector<PackageFile> files;};
Manifest ReadManifest(const fs::path& root) {
  const auto data=ReadJson(LocalPath(root,kManifest));
  const auto format=data.at("format").get<int>();
  Require((format==2 || format==3) && data.at("flavor")=="Public" && data.at("platform")=="win-x64" &&
          data.at("archiveLayout")=="flat" && data.at("sourceIncluded")==false &&
          data.at("dataGames").is_array() && data.at("dataGames").empty() &&
          data.at("futariContent").is_array() && data.at("futariContent").empty() &&
          data.at("symbolsIncluded")==false,"Expected a flat Windows program package");
  Manifest manifest{data.at("version").get<std::string>(),{}};
  Require(ParseVersion(manifest.version).has_value(),"Invalid package version");
  const auto& files=data.at("files");
  Require(files.is_array() && !files.empty() && files.size()<=kFileLimit,"Invalid package file inventory");
  std::set<std::wstring,PathNameLess> names;
  uint64_t total{};
  for(const auto& row:files) {
    PackageFile entry{row.at("path").get<std::string>(),row.at("sha256").get<std::string>(),
                      row.at("role").get<std::string>(),row.at("bytes").get<uint64_t>()};
    Require(row.at("bytes").is_number_unsigned() && entry.bytes<=kExpandedLimit-total &&
            ValidSha256(entry.sha256) && Managed(entry.name,entry.role) &&
            names.insert(FromUtf8(entry.name).native()).second,"Invalid or unmanaged package file");
    (void)LocalPath(root,entry.name);
    total+=entry.bytes;
    manifest.files.push_back(std::move(entry));
  }
  Require(std::ranges::find(manifest.files,kLauncher,&PackageFile::name)!=manifest.files.end(),"Package launcher is missing");
  return manifest;
}
std::vector<PackageFile> VerifyPackage(const fs::path& root,std::string_view tag) {
  auto manifest=ReadManifest(root);
  Require(ParseVersion(manifest.version)==ParseVersion(tag),"Package version differs from the selected release");
  std::set<std::string> names{kManifest,kSums};
  for(const auto& file:manifest.files) {
    const auto path=LocalPath(root,file.name);
    Require(fs::is_regular_file(path) && fs::file_size(path)==file.bytes && Sha256(path)==file.sha256,
            "Extracted package file differs from its manifest");
    names.insert(file.name);
  }
  for(const auto& entry:fs::recursive_directory_iterator(root)) {
    const auto relative=Utf8(fs::path(entry.path().lexically_relative(root).generic_wstring()));
    const auto path=LocalPath(root,relative);
    if(entry.is_directory())continue;
    Require(fs::is_regular_file(path) && names.erase(relative)==1,"Unexpected file in program archive");
  }
  Require(names.empty(),"Program archive is incomplete");
  for(const auto* name:{kManifest,kSums}) {
    const auto path=LocalPath(root,name);
    Require(fs::file_size(path)<=kMetadataLimit,"Program archive metadata is too large");
    manifest.files.push_back({name,Sha256(path),{},fs::file_size(path)});
  }
  // Keep an executable launcher available throughout installation and recovery.
  std::stable_partition(manifest.files.begin(),manifest.files.end(),[](const auto& file){return file.name!=kLauncher;});
  return std::move(manifest.files);
}
fs::path ArchivePath(const fs::path& root,const Release& release) {
  Require(TrustedProgram(release),"Release has no verified Windows program asset");
  return LocalPath(UpdateStorage(root),release.tag+"-"+release.program->sha256+".zip");
}
bool ArchiveMatches(const fs::path& path,const ProgramAsset& asset) {
  return fs::is_regular_file(path) && fs::file_size(path)==asset.bytes && Sha256(path)==asset.sha256;
}
bool DownloadHost(std::wstring_view host) {
  return host==L"github.com" || host==L"release-assets.githubusercontent.com" || host==L"objects.githubusercontent.com";
}
bool IsDownloadCacheFile(std::string_view name) {
  if(name.ends_with(".part")) {
    name.remove_suffix(5);
    if(name.starts_with("download-")) {
      name.remove_prefix(9);
      const auto dash=name.find('-');
      const auto decimal=[](std::string_view value) {
        return !value.empty() && value.find_first_not_of("0123456789")==value.npos;
      };
      return dash!=name.npos && decimal(name.substr(0,dash)) && decimal(name.substr(dash+1));
    }
  }
  if(!name.ends_with(".zip"))return false;
  name.remove_suffix(4);
  const auto dash=name.find('-');
  return dash!=name.npos && ParseVersion(name.substr(0,dash)) && ValidSha256(name.substr(dash+1));
}
void Restart(HANDLE file) {
  const LARGE_INTEGER start{};
  Require(SetFilePointerEx(file,start,nullptr,FILE_BEGIN) && SetEndOfFile(file),"Cannot restart the program download");
}
// Downloads into 'file', continuing a partial download left by an earlier
// launcher session. The caller verifies the complete archive's SHA-256.
void FetchArchive(const ProgramAsset& asset,const fs::path& file) {
  Handle output{CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr)};
  Require(output.value!=INVALID_HANDLE_VALUE,"Cannot open partial update download");
  LARGE_INTEGER existing{};
  Require(GetFileSizeEx(output.value,&existing),"Cannot read partial update download");
  uint64_t received=uint64_t(existing.QuadPart);
  if(received>asset.bytes){Restart(output.value);received=0;}
  if(received==asset.bytes)return;
  HttpHandle session(WinHttpOpen(L"EVAC-PC-LABEL-program/1",WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                 WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
  Require(WinHttpSetTimeouts(session.value,5000,5000,15000,15000),"Cannot set download timeouts");
  auto url=FromUtf8(asset.url).native();
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(45);
  for(int redirects=0;redirects<5;++redirects) {
    URL_COMPONENTSW parsed{};parsed.dwStructSize=sizeof(parsed);
    parsed.dwHostNameLength=parsed.dwUrlPathLength=parsed.dwExtraInfoLength=DWORD(-1);
    parsed.dwUserNameLength=parsed.dwPasswordLength=DWORD(-1);
    Require(WinHttpCrackUrl(url.c_str(),DWORD(url.size()),0,&parsed) &&
            parsed.nScheme==INTERNET_SCHEME_HTTPS && parsed.nPort==INTERNET_DEFAULT_HTTPS_PORT &&
            !parsed.dwUserNameLength && !parsed.dwPasswordLength && parsed.dwUrlPathLength,
            "Invalid GitHub download redirect");
    const std::wstring host(parsed.lpszHostName,parsed.dwHostNameLength);
    Require(DownloadHost(host),"Unexpected GitHub download host");
    std::wstring target(parsed.lpszUrlPath,parsed.dwUrlPathLength);
    if(parsed.dwExtraInfoLength)target.append(parsed.lpszExtraInfo,parsed.dwExtraInfoLength);
    HttpHandle connection(WinHttpConnect(session.value,host.c_str(),parsed.nPort,0));
    HttpHandle request(WinHttpOpenRequest(connection.value,L"GET",target.c_str(),nullptr,
                        WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
    DWORD disabled=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
    const auto range=received?L"Range: bytes="+std::to_wstring(received)+L"-\r\n":std::wstring{};
    Require(WinHttpSetOption(request.value,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled)) &&
            WinHttpSendRequest(request.value,range.empty()?WINHTTP_NO_ADDITIONAL_HEADERS:range.c_str(),
                               range.empty()?0:DWORD(-1),WINHTTP_NO_REQUEST_DATA,0,0,0) &&
            WinHttpReceiveResponse(request.value,nullptr),"GitHub download connection failed");
    DWORD status{},size=sizeof(status);
    Require(WinHttpQueryHeaders(request.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX),"Cannot read download status");
    if(status>=300 && status<400) {
      std::array<wchar_t,8192> location{};size=DWORD(sizeof(location));
      Require(WinHttpQueryHeaders(request.value,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,
              location.data(),&size,WINHTTP_NO_HEADER_INDEX),"GitHub download redirect is missing");
      url.assign(location.data(),size/sizeof(wchar_t));
      while(!url.empty() && url.back()==0)url.pop_back();
      continue;
    }
    if(status==206 || (status==416 && received)) {
      std::array<wchar_t,128> content_range{};size=DWORD(sizeof(content_range));
      const bool valid=status==206 && WinHttpQueryHeaders(request.value,WINHTTP_QUERY_CONTENT_RANGE,WINHTTP_HEADER_NAME_BY_INDEX,
              content_range.data(),&size,WINHTTP_NO_HEADER_INDEX) &&
              ResumedRange(std::wstring_view(content_range.data(),size/sizeof(wchar_t)),received,asset.bytes);
      if(!valid) {
        Require(received!=0,"Invalid Content-Range on a full program download");
        Restart(output.value);received=0;
        continue; // Retry this URL once without a Range header.
      }
    }
    else if(status==200){Restart(output.value);received=0;}
    else throw std::runtime_error("GitHub download HTTP "+std::to_string(status));
    const LARGE_INTEGER end{};
    Require(SetFilePointerEx(output.value,end,nullptr,FILE_END),"Cannot continue the program download");
    std::array<unsigned char,128*1024> buffer{};
    for(;;) {
      DWORD read{},written{};
      Require(std::chrono::steady_clock::now()<deadline &&
              WinHttpReadData(request.value,buffer.data(),DWORD(buffer.size()),&read),"Program download interrupted");
      if(!read)break;
      Require(read<=asset.bytes-received && WriteFile(output.value,buffer.data(),read,&written,nullptr) &&
              read==written,"Program download exceeds its size or cannot be written");
      received+=read;
    }
    Require(received==asset.bytes && FlushFileBuffers(output.value),"Program download is incomplete");
    return;
  }
  throw std::runtime_error("Too many GitHub download redirects");
}
Handle Spawn(const fs::path& executable,std::wstring_view arguments,const fs::path& root) {
  auto command=QuoteArgument(executable.native())+L" "+std::wstring(arguments);
  STARTUPINFOW startup{};startup.cb=sizeof(startup);
  PROCESS_INFORMATION process{};
  Require(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
                         root.c_str(),&startup,&process)!=FALSE,"Cannot start update process");
  CloseHandle(process.hThread);
  return {process.hProcess};
}
void Extract(const fs::path& archive,const fs::path& destination) {
  std::array<wchar_t,MAX_PATH> system{};
  const auto length=GetSystemDirectoryW(system.data(),DWORD(system.size()));
  Require(length && length<system.size(),"Cannot locate Windows tar");
  const auto tar=fs::path(system.data())/"tar.exe";
  // Only the cache-relative archive name needs to go through tar's argument parser.
  const auto command=L"-xf "+QuoteArgument(archive.lexically_relative(destination).native());
  const auto process=Spawn(tar,command,destination);
  DWORD code{};
  Require(WaitForSingleObject(process.value,INFINITE)==WAIT_OBJECT_0 &&
          GetExitCodeProcess(process.value,&code) && !code,"Cannot extract the verified program ZIP");
}
void ResetTransaction(const fs::path& storage) {
  const auto path=LocalPath(storage,"transaction");
  if(!fs::exists(path))return;
  const auto resolved=fs::canonical(path);
  Require(Within(resolved,storage) && resolved!=storage,"Invalid update transaction directory");
  fs::remove_all(resolved);
}
std::vector<fs::path> DataDirectories(const fs::path& root) {
  const auto ini=Ini::Load(ConfigPath(root));
  std::vector<fs::path> directories;
  for(const auto& game:LauncherCatalogue()) {
    const auto data=Resolve(root,ini.DataDirectory(game));
    const auto content=ini.ContentDirectory(game,data);
    directories.push_back(data);
    if(!content.empty())directories.push_back(Resolve(root,content));
  }
  return directories;
}
void CheckGameFiles(const fs::path& root,const fs::path& target,std::string_view name,
                    const std::vector<fs::path>& directories) {
  const auto guide=GameGuideRoot(name);
  for(const auto& data:directories) {
    if(!Within(target,data) && !Within(data,target))continue;
    const auto canonical_guide=guide && Within(data,root/(*guide)) && Within(root/(*guide),data);
    Require(canonical_guide,"Program update overlaps configured game data");
  }
}
}

void DownloadProvider(const ProgramAsset& asset,const fs::path& path) {
  FetchArchive(asset,path);
}

bool ResumedRange(std::wstring_view header,uint64_t start,uint64_t total) {
  // RFC 9110: "bytes <first>-<last>/<complete length>".
  constexpr std::wstring_view prefix=L"bytes ";
  while(!header.empty() && (header.back()==L'\0' || header.back()==L' '))header.remove_suffix(1);
  if(!header.starts_with(prefix))return false;
  header.remove_prefix(prefix.size());
  const auto number=[&](std::wstring_view::size_type stop)->std::optional<uint64_t> {
    if(stop==0 || stop==header.npos || stop>20)return {};
    uint64_t value{};
    for(const auto c:header.substr(0,stop)) {
      if(c<L'0' || c>L'9' || value>(UINT64_MAX-uint64_t(c-L'0'))/10)return {};
      value=value*10+uint64_t(c-L'0');
    }
    header.remove_prefix(std::min(stop+1,header.size()));
    return value;
  };
  const auto first=number(header.find(L'-'));
  const auto last=first?number(header.find(L'/')):std::nullopt;
  const auto length=last?number(header.size()):std::nullopt;
  return length && header.empty() && start<total && *first==start && *length==total && *last==total-1;
}
fs::path PartialDownload(const fs::path& root,const Release& release) {
  const auto archive=ArchivePath(root,release);
  return LocalPath(archive.parent_path(),Utf8(archive.filename())+".part");
}
bool PackagedInstallation(const fs::path& root,std::string_view version) noexcept {
  try {
    return fs::is_regular_file(LocalPath(root,kLauncher)) &&
           fs::is_regular_file(LocalPath(root,kSums)) && ParseVersion(ReadManifest(root).version)==ParseVersion(version);
  }catch(...){return false;}
}
bool RecoveryPending(const fs::path& root) {
  if(!fs::exists(root/"user-data/updates/pending.json"))return false;
  return fs::exists(LocalPath(UpdateStorage(root),kJournal));
}
void DownloadProgram(const fs::path& root,const Release& release) {
  const auto destination=ArchivePath(root,release),partial=PartialDownload(root,release);
  const auto storage=destination.parent_path();
  fs::create_directories(storage);
  // Only the selected release's archive and partial download are kept. Earlier
  // launchers named partial files per process and left them when closed.
  for(const auto& entry:fs::directory_iterator(storage)) {
    const auto& path=entry.path();
    if(path==destination || path==partial || !IsDownloadCacheFile(Utf8(path.filename())))continue;
    const DWORD flags=GetFileAttributesW(path.c_str());
    if(flags!=INVALID_FILE_ATTRIBUTES && !(flags&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
      DeleteFileW(path.c_str());
  }
  if(ArchiveMatches(destination,*release.program)){DeleteFileW(partial.c_str());return;}
  // A network failure keeps the partial file so the next attempt continues it.
  FetchArchive(*release.program,partial);
  if(!ArchiveMatches(partial,*release.program)) {
    DeleteFileW(partial.c_str());
    throw std::runtime_error("Program ZIP failed SHA-256 verification");
  }
  Move(partial,destination);
}
void RecoverProgram(const fs::path& root) {
  const auto storage=UpdateStorage(root),journal=LocalPath(storage,kJournal);
  if(!fs::exists(journal))return;
  const auto saved=ReadJson(journal);
  const auto& files=saved.at("files");
  Require(saved.at("schema")==1 && files.is_array() && files.size()<=kFileLimit+2,"Invalid update recovery journal");
  const auto directories=DataDirectories(root);
  const auto transaction=LocalPath(storage,"transaction");
  const auto backup=LocalPath(transaction,"backup");
  for(auto it=files.rbegin();it!=files.rend();++it) {
    const auto name=it->at("name").get<std::string>(),incoming=it->at("incoming").get<std::string>(),
               before=it->at("before").get<std::string>(),role=it->at("role").get<std::string>();
    Require((Managed(name,role) || name==kManifest || name==kSums) &&
            ValidSha256(incoming) && (before.empty() || ValidSha256(before)),"Invalid recovery file");
    const auto target=LocalPath(root,name);
    CheckGameFiles(root,target,name,directories);
    const auto installed=fs::is_regular_file(target)?Sha256(target):std::string{};
    if(installed==before)continue;
    Require(installed==incoming,"A program file changed during update recovery");
    if(before.empty()) {
      Require(DeleteFileW(target.c_str())!=FALSE,"Cannot remove a newly installed update file");
    }else{
      const auto original=LocalPath(backup,name);
      Require(fs::is_regular_file(original) && Sha256(original)==before,"Update backup differs from its journal");
      Move(original,target);
    }
  }
  Require(DeleteFileW(journal.c_str())!=FALSE,"Cannot complete update recovery");
  try {ResetTransaction(storage);}catch(...){}
}
void InstallProgram(const fs::path& root,const Release& release) {
  Require(TrustedProgram(release),"Program release is invalid");
  const auto storage=UpdateStorage(root);
  Require(!RecoveryPending(root),"Recover the interrupted update before installing");
  const auto current=ReadManifest(root);
  Require(Newer(current.version,release),"Program update must be newer than the installed version");
  const auto archive=ArchivePath(root,release);
  const Handle archive_lock{CreateFileW(archive.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                                        FILE_ATTRIBUTE_NORMAL,nullptr)};
  Require(archive_lock.value!=INVALID_HANDLE_VALUE && ArchiveMatches(archive,*release.program),"Program ZIP failed verification");
  ResetTransaction(storage);
  const auto transaction=LocalPath(storage,"transaction");
  const auto incoming=LocalPath(transaction,"incoming"),backup=LocalPath(transaction,"backup");
  fs::create_directories(incoming);
  Extract(archive,incoming);
  const auto files=VerifyPackage(incoming,release.tag);
  const auto directories=DataDirectories(root);
  std::set<std::wstring,PathNameLess> owned{FromUtf8(kManifest).native(),FromUtf8(kSums).native()};
  for(const auto& file:current.files)owned.insert(FromUtf8(file.name).native());
  auto changes=Json::array();
  for(const auto& file:files) {
    const auto target=LocalPath(root,file.name);
    CheckGameFiles(root,target,file.name,directories);
    std::string before;
    if(fs::exists(target)) {
      Require(fs::is_regular_file(target),"Program update destination is not a file");
      before=Sha256(target);
      if(!owned.contains(FromUtf8(file.name).native()))throw std::runtime_error("Program update would overwrite "+file.name);
      if(before==file.sha256)continue;
      const auto original=LocalPath(backup,file.name);
      fs::create_directories(original.parent_path());
      fs::copy_file(target,original);
      Require(Sha256(original)==before,"Installed file changed while making an update backup");
    }
    changes.push_back({{"name",file.name},{"incoming",file.sha256},{"before",before},{"role",file.role}});
  }
  const auto journal=LocalPath(storage,kJournal);
  WriteJournal(journal,Json{{"schema",1},{"files",changes}});
  try {
    for(const auto& entry:changes) {
      const auto& name=entry.at("name").get_ref<const std::string&>();
      const auto target=LocalPath(root,name);
      const auto& before=entry.at("before").get_ref<const std::string&>();
      const auto unchanged=before.empty()?!fs::exists(target):fs::is_regular_file(target) && Sha256(target)==before;
      Require(unchanged,"An installed file changed during the update");
      fs::create_directories(target.parent_path());
      Move(LocalPath(incoming,name),target);
    }
    Require(DeleteFileW(journal.c_str())!=FALSE,"Cannot finish program update");
  }catch(...) {
    RecoverProgram(root);
    throw;
  }
  try {ResetTransaction(storage);}catch(...){}
}
void StartProgramWorker(const fs::path& root,std::wstring_view action) {
  const auto storage=UpdateStorage(root);
  fs::create_directories(storage);
  const auto worker=LocalPath(storage,"apply.exe");
  if(action!=L"recover" || !fs::is_regular_file(worker)) {
    const auto manifest=ReadManifest(root);
    for(const auto& file:manifest.files) {
      if(file.role=="redist" && file.name.find('/')==file.name.npos)
        fs::copy_file(LocalPath(root,file.name),LocalPath(storage,file.name),fs::copy_options::overwrite_existing);
    }
    fs::copy_file(LocalPath(root,kLauncher),worker,fs::copy_options::overwrite_existing);
  }
  const auto arguments=L"--root "+QuoteArgument(root.native())+L" --apply-update "+QuoteArgument(action)+
                       L" --update-parent "+std::to_wstring(GetCurrentProcessId());
  (void)Spawn(worker,arguments,root);
}
int RunProgramWorker(const fs::path& root,std::wstring_view action,unsigned long parent) {
  const Handle previous{OpenProcess(SYNCHRONIZE,FALSE,parent)};
  if(previous.value)Require(WaitForSingleObject(previous.value,15000)==WAIT_OBJECT_0,"The launcher is still closing");
  {
    LauncherInstance instance(root);
    Require(instance.ActivateOrAcquire(),"Close the other launcher before updating");
    GameSession game_session(root);
    if(action==L"recover")RecoverProgram(root);
    else {
      const auto state=Load(root);
      Require(state.latest && FromUtf8(state.latest->tag).native()==action,"The requested update is unavailable");
      InstallProgram(root,*state.latest);
      DeleteFileW(ArchivePath(root,*state.latest).c_str());
    }
  }
  (void)Spawn(LocalPath(root,kLauncher),L"--root "+QuoteArgument(root.native()),root);
  return 0;
}
}
