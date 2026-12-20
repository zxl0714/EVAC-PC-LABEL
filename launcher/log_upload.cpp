#include "launcher/log_retention.h"
#include "log_upload.h"
#include "report_transfer.h"
#include "log_archive.h"
#include "windows_fault_event.h"
#include "launcher/data_report.h"
#include "common/launch.h"
#include "common/settings.h"
#include "common/crash_details.h"
#include <winhttp.h>
#include <commctrl.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <memory>
#include <set>
#include <map>
#include <mutex>
#include <thread>

namespace cave::launcher::reports {
namespace {
using Json=nlohmann::json;
constexpr uint64_t ZipLimit=32ull*1024*1024;
bool Plain(const fs::path& path) {
  const auto flags=GetFileAttributesW(path.c_str());
  return flags!=INVALID_FILE_ATTRIBUTES && !(flags&FILE_ATTRIBUTE_REPARSE_POINT);
}
std::wstring SessionLabel(const Session& session) {
  const auto run=session.directory.filename().wstring();SYSTEMTIME utc{},local{};
  std::wstring time=run;
  if(run.size()>=19 && swscanf_s(run.c_str(),L"run-%4hu%2hu%2huT%2hu%2hu%2hu",
      &utc.wYear,&utc.wMonth,&utc.wDay,&utc.wHour,&utc.wMinute,&utc.wSecond)==6 &&
      SystemTimeToTzSpecificLocalTime(nullptr,&utc,&local)) {
    wchar_t text[40]{};swprintf_s(text,L"%04u-%02u-%02u  %02u:%02u",local.wYear,local.wMonth,local.wDay,local.wHour,local.wMinute);time=text;
  }
  return FromUtf8(FindLauncherGame(session.game).name).wstring()+L"  ·  "+time;
}
std::string Read(const fs::path& path,size_t limit) {
  const auto size=fs::file_size(path);
  if(size>limit)throw std::runtime_error("Report exceeds the upload size limit");
  std::string bytes(size,'\0');std::ifstream stream(path,std::ios::binary);
  if(!stream.read(bytes.data(),std::streamsize(size)))throw std::runtime_error("Cannot read report file");
  return bytes;
}
struct RunProcess {
  uint64_t pid{},created{};
};
RunProcess ReadRunProcess(const fs::path& directory) {
  const auto iniPath=directory/L"run.ini",jsonPath=directory/L"run.json";
  RunProcess result;
  if(fs::is_regular_file(iniPath) && Plain(iniPath)) {
    const auto ini=Ini::Load(iniPath);
    if(const auto value=ini.Get("run","pid"))result.pid=std::stoull(value->text);
    if(const auto value=ini.Get("run","process_created"))result.created=std::stoull(value->text);
  } else if(fs::is_regular_file(jsonPath) && Plain(jsonPath)) {
    const auto metadata=Json::parse(Read(jsonPath,1024*1024));
    result.pid=metadata.value("pid",uint64_t{});result.created=metadata.value("processCreated",uint64_t{});
  }
  return result;
}
void Write(const fs::path& path,std::string_view text) {
  std::ofstream stream(path,std::ios::binary);stream.write(text.data(),std::streamsize(text.size()));
  if(!stream)throw std::runtime_error("Cannot write report file");
}
struct Internet {
  HINTERNET value{};
  ~Internet(){if(value)WinHttpCloseHandle(value);}
};
void Check(BOOL okay){if(!okay)throw RequestError("Network request failed ("+std::to_string(GetLastError())+")",true);}

class ReportClient {
public:
  ReportClient(std::string endpoint,std::string_view route) {
    while(endpoint.ends_with('/'))endpoint.pop_back();
    const auto address=FromUtf8(endpoint+std::string(route)).wstring();
    URL_COMPONENTS url{};url.dwStructSize=sizeof(url);
    url.dwHostNameLength=url.dwUrlPathLength=url.dwExtraInfoLength=DWORD(-1);
    url.dwUserNameLength=url.dwPasswordLength=DWORD(-1);
    if(!WinHttpCrackUrl(address.c_str(),DWORD(address.size()),0,&url) ||
       (url.nScheme!=INTERNET_SCHEME_HTTPS && url.nScheme!=INTERNET_SCHEME_HTTP) || url.dwExtraInfoLength || url.dwUserNameLength)
      throw std::runtime_error("Invalid report server address");
    const std::wstring host(url.lpszHostName,url.dwHostNameLength);
    path_.assign(url.lpszUrlPath,url.dwUrlPathLength);
    https_=url.nScheme==INTERNET_SCHEME_HTTPS;
    if(!https_ && host!=L"127.0.0.1" && host!=L"localhost")throw std::runtime_error("Report server requires HTTPS");
    session_.value=WinHttpOpen(L"EVAC-PC-LABEL-reports/1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0);
    Check(session_.value!=nullptr);
    const auto timeout=route=="/file-reports"?120000:30000;
    Check(WinHttpSetTimeouts(session_.value,5000,5000,timeout,timeout));
    connection_.value=WinHttpConnect(session_.value,host.c_str(),url.nPort,0);
    Check(connection_.value!=nullptr);
  }

  Json Request(const wchar_t* method,std::wstring_view suffix,std::wstring_view headers,std::string_view body,DWORD expected) {
    const auto path=path_+std::wstring(suffix);
    Internet request{WinHttpOpenRequest(connection_.value,method,path.c_str(),nullptr,WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES,https_?WINHTTP_FLAG_SECURE:0)};
    Check(request.value!=nullptr);
    DWORD redirects=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    Check(WinHttpSetOption(request.value,WINHTTP_OPTION_REDIRECT_POLICY,&redirects,sizeof(redirects)));
    DWORD autologon=WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    Check(WinHttpSetOption(request.value,WINHTTP_OPTION_AUTOLOGON_POLICY,&autologon,sizeof(autologon)));
    const auto len=DWORD(body.size());
    Check(WinHttpSendRequest(request.value,headers.data(),DWORD(headers.size()),
                             len?const_cast<char*>(body.data()):nullptr,len,len,0));
    Check(WinHttpReceiveResponse(request.value,nullptr));
    DWORD status{},size=sizeof(status);
    Check(WinHttpQueryHeaders(request.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&size,nullptr));
    if(status!=expected)throw RequestError("Upload failed (HTTP "+std::to_string(status)+")",status==429 || status>=500);
    std::string response;std::array<char,4096> buffer{};
    for(DWORD read{};;) {
      Check(WinHttpReadData(request.value,buffer.data(),DWORD(buffer.size()),&read));
      if(!read)break;
      response.append(buffer.data(),read);
      if(response.size()>16384)throw std::runtime_error("Invalid report response");
    }
    return Json::parse(response);
  }

private:
  Internet session_,connection_;
  std::wstring path_;
  bool https_{};
};

std::string Version(const fs::path& root) {
  try {return Json::parse(Read(root/L"release.json",128*1024)).at("version").get<std::string>();}
  catch(const std::exception&){return "development";}
}
}

static void RecordInspection(const fs::path& root, std::string_view game, const std::string& diagnostic) {
  static std::mutex gate; static std::map<fs::path, std::string> recorded;
  std::lock_guard lock(gate);
  const auto base = DataChild(root, "logs/" + std::string(game));
  if (recorded[base] == diagnostic) return;
  SYSTEMTIME now{}; GetSystemTime(&now); wchar_t name[96]{};
  swprintf_s(name,L"run-%04u%02u%02uT%02u%02u%02u%03uZ-%lu-launcher",
      now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,GetCurrentProcessId());
  const auto directory = base / name; fs::create_directories(directory);
  Write(directory/L"runtime-check.txt", diagnostic);
  recorded[base] = diagnostic;
}
void RecordRuntimeFailure(const fs::path& root, std::string_view game) {
  RecordInspection(root,game,RuntimeDiagnostic(FindGame(game),root));
}
std::vector<Session> Recent(const fs::path& root) {
  const auto logs=DataChild(root,"logs");std::vector<Session> result;
  if(IsLinkedPath(root/"logs") || !fs::exists(logs))return result;
  const auto ini=Ini::Load(ConfigPath(root));
  for(const auto& game:LauncherCatalogue()) {
    const auto data=Resolve(root,ini.DataDirectory(game));
    if(Within(logs,data) || Within(data,logs))throw std::runtime_error("Log folder overlaps game data");
  }
  for(const auto& game:LauncherCatalogue()) {
    if(IsLinkedPath(logs/game.id))continue;
    const auto directory=DataChild(logs,game.id);
    if(!fs::exists(directory))continue;
    for(const auto& entry:fs::directory_iterator(directory)) {
      const auto name=entry.path().filename().wstring();
      if(!Plain(entry.path()) || !entry.is_directory() ||
         (!name.starts_with(L"run-") && !name.starts_with(L"startup-error-")))continue;
      result.push_back({std::string(game.id),entry.path(),entry.last_write_time()});
    }
  }
  std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.modified>b.modified;});
  if(result.size()>30)result.resize(30);
  return result;
}

const char* ShortcutName(CloseShortcut shortcut) noexcept {
  switch(shortcut) {
  case CloseShortcut::Keyboard:return "keyboard";
  case CloseShortcut::Controller:return "controller";
  default:return "none";
  }
}

void RecordProcessExit(const fs::path& root,std::string_view game,DWORD pid,uint64_t created,DWORD code,CloseShortcut shortcut) noexcept {
  if(!pid || !created)return;
  try {
    const auto base=DataChild(root,"logs/"+std::string(game));
    const auto suffix=L"Z-"+std::to_wstring(pid);
    for(const auto& entry:fs::directory_iterator(base)) {
      const auto name=entry.path().filename().wstring();
      if(!name.starts_with(L"run-") || !name.ends_with(suffix) || !Plain(entry.path()) || !entry.is_directory())continue;
      // PID reuse can leave multiple run folders with this suffix.
      RunProcess identity;
      try {identity=ReadRunProcess(entry.path());} catch(const std::exception&){continue;}
      if(identity.pid!=pid || identity.created!=created)continue;
      char text[192]{};
      const auto size=std::snprintf(text,sizeof(text),"source=launcher_process_handle\npid=%lu\nprocess_created=%llu\nexit_code=%lu\nexit_code_hex=0x%08lx\nlauncher_close_shortcut=%s\n",
                                    pid,static_cast<unsigned long long>(created),code,code,ShortcutName(shortcut));
      if(size<=0 || static_cast<size_t>(size)>=sizeof(text))return;
      const auto receipt=entry.path()/L"launcher-exit.txt";
      const auto temporary=entry.path()/(L"launcher-exit-"+std::to_wstring(GetCurrentProcessId())+L"-"+
                                         std::to_wstring(GetCurrentThreadId())+L".tmp");
      const auto file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
      if(file==INVALID_HANDLE_VALUE)return;
      DWORD written{};
      const bool complete=WriteFile(file,text,DWORD(size),&written,nullptr) && written==DWORD(size);
      CloseHandle(file);
      if(!complete || !MoveFileExW(temporary.c_str(),receipt.c_str(),MOVEFILE_WRITE_THROUGH))DeleteFileW(temporary.c_str());
      return;
    }
  } catch(const std::exception&) { /* Optional diagnostics must not interrupt returning to the launcher. */ }
}

std::string ProcessAtUpload(const Session& session) {
  try {
    const auto [pid,expected]=ReadRunProcess(session.directory);
    auto text="pid="+std::to_string(pid)+"\nprocess_created="+std::to_string(expected)+"\n";
    if(!pid || pid>MAXDWORD || !expected)return text+"process_state=identity_unavailable\n";
    const auto finished=[&](std::string state) {
      try {state+=WindowsApplicationFault(DWORD(pid),expected);}
      catch(const std::exception&) {state+="windows_fault=query_unavailable\n";}
      return text+state;
    };
    const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,DWORD(pid));
    if(!process) {
      const auto error=GetLastError();
      return finished(std::string("process_state=")+(error==ERROR_INVALID_PARAMETER?"not_found":"query_failed")+
          "\nwindows_error="+std::to_string(error)+"\n");
    }
    FILETIME created{},exited{},kernel{},user{};DWORD code{};
    const bool readable=GetProcessTimes(process,&created,&exited,&kernel,&user) && GetExitCodeProcess(process,&code);
    const auto wait=WaitForSingleObject(process,0);CloseHandle(process);
    if(!readable)return finished("process_state=query_failed\n");
    const auto actual=(uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
    if(actual!=expected)return finished("process_state=pid_reused\n");
    if(wait==WAIT_TIMEOUT)return text+"process_state=running\n";
    if(wait==WAIT_OBJECT_0)return finished("process_state=exited\nexit_code="+std::to_string(code)+"\n");
    return text+"process_state=query_failed\n";
  }catch(const std::exception&){return "process_state=metadata_unreadable\n";}
}

fs::path Package(const fs::path& root,const Session& session,std::string_view message) {
  if(message.size()>8000 || !ValidUtf8(message))throw std::runtime_error("Message is too long");
  // Resolve a known run beneath logs; never walk game data or linked folders.
  LogAccess access(DataChild(root,"logs"),false);
    const auto runs=Recent(root);
  if(std::none_of(runs.begin(),runs.end(),[&](const auto& s){return s.game==session.game && s.directory==session.directory;}))
    throw std::runtime_error("The selected log session is no longer available");
  GUID guid{};if(FAILED(CoCreateGuid(&guid)))throw std::runtime_error("Cannot create report ID");
  wchar_t id[40]{};StringFromGUID2(guid,id,40);
  const auto output=DataChild(root,"user-data/reports/"+Utf8(std::wstring_view(id+1,36)));
  ReportNotes notes;
  for (auto it=fs::recursive_directory_iterator(session.directory); it!=fs::recursive_directory_iterator(); ++it) {
    if (it.depth()>=3 || !Plain(it->path())) it.disable_recursion_pending();
    if (!Plain(it->path()) || !it->is_regular_file() || it->path().extension()!=L".dmp") continue;
    std::string text="dump="+Utf8(it->path().lexically_relative(session.directory))+"\n";
    try { text+=SummarizeCrashDump(it->path()); }
    catch(const std::exception& error) { text+="summary_error="+std::string(error.what())+"\n"; }
    unsigned index=unsigned(notes.size())+1;
    std::string name;
    do { name="auto-crash-"+std::to_string(index++)+".txt"; }
    while(notes.contains(name) || fs::exists(session.directory/name));
    notes.emplace(std::move(name), std::move(text));
    if (notes.size()==16) break;
  }
  notes["runtime-at-upload.txt"]="Runtime files checked at upload time:\n"+RuntimeDiagnostic(FindLauncherGame(session.game),root);
  notes["process-at-upload.txt"]=ProcessAtUpload(session);
  const auto settings=ResolveSharedSettings(Ini::Load(ConfigPath(root)));
  auto run=Utf8(session.directory.filename());
  if (!run.starts_with("run-")) run="run-"+run;
  const auto body=BuildLogArchive(session.directory, {{"schema",1},{"game",session.game},{"run",run},
      {"nickname",settings.nickname},{"message",message},{"version",Version(root)}}, notes);
  fs::create_directories(output.parent_path());
  if(!fs::create_directory(output)) throw std::runtime_error("Cannot allocate report directory");
  const auto archive=output/L"report.zip";
  try { Write(archive,body); }
  catch(...) { std::error_code ec;fs::remove(archive,ec);fs::remove(output,ec);throw; }
  return archive;
}

std::string SendMessageOnly(const fs::path& root,std::string_view game,const fs::path& text,std::string_view message) {
    if(message.empty() || message.size()>8000 || !ValidUtf8(message))throw std::runtime_error("Invalid feedback");
    const auto settings=ResolveSharedSettings(Ini::Load(ConfigPath(root)));
    const auto body=BuildLogArchive(text, {{"schema",1},{"game",game},{"run","run-feedback"},
        {"nickname",settings.nickname},{"message",message},{"version",Version(root)},});
    ReportClient client(settings.endpoint,"/reports");
    return Receipt(client.Request(L"POST",L"",L"Content-Type: application/zip\r\n",body,201));
}

std::string Upload(std::string endpoint,const fs::path& archive) {
  ReportClient client(std::move(endpoint),"/reports");
  const auto body=Read(archive,ZipLimit);
  return Receipt(client.Request(L"POST",L"",L"Content-Type: application/zip\r\n",body,201));
}

namespace {


struct FileUpload : FileTransfer {
  std::wstring authorization;
  std::string endpoint;
  FileUpload(const fs::path& root,std::string_view game,const fs::path& path,std::string_view note)
      :FileTransfer(path,game,note,Version(root)),endpoint(ResolveSharedSettings(Ini::Load(ConfigPath(root))).endpoint) {
    GUID guid{};
    if(FAILED(CoCreateGuid(&guid)))throw std::runtime_error("Cannot create upload ID");
    wchar_t token[40]{};StringFromGUID2(guid,token,40);
    authorization=L"Authorization: Bearer ";
    for(const auto ch:std::wstring_view(token+1,36))if(ch!=L'-')authorization+=static_cast<wchar_t>(towlower(ch));
    authorization+=L"\r\n";
  }
  std::string Run(const std::atomic_bool& cancel,const UploadProgress& progress) {
    ReportClient client(endpoint,"/file-reports");
    return FileTransfer::Run(cancel,progress,[&](const char* method,const std::string& suffix,const char* type,
                                               std::string_view body,unsigned expected) {
      auto headers=authorization;
      if(*type)headers+=L"Content-Type: "+FromUtf8(type).wstring()+L"\r\n";
      return client.Request(FromUtf8(method).c_str(),FromUtf8(suffix).wstring(),headers,body,expected);
    });
  }
};
}

std::string UploadFile(const fs::path& root,std::string_view game,const fs::path& path,std::string_view message,
                       const std::function<void(uint64_t,uint64_t)>& progress) {
  FileUpload upload(root,game,path,message);
  return upload.Run(std::atomic_bool{false},progress);
}

}
