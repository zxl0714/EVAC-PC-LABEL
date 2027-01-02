#include "transport.h"
#include <algorithm>
#include <stdexcept>
#include <memory>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>
#endif

namespace evac {
namespace {
void Check(bool ok) {if(!ok)throw std::runtime_error("Network request failed");}
#ifdef _WIN32
struct Handle {
  HINTERNET value;
  explicit Handle(HINTERNET h):value(h){Check(h!=nullptr);}
  ~Handle(){WinHttpCloseHandle(value);}
};
std::string Header(HINTERNET req,const wchar_t* key) {
  wchar_t data[128]{};
  DWORD bytes=sizeof(data);
  if(!WinHttpQueryHeaders(req,WINHTTP_QUERY_CUSTOM,key,data,&bytes,nullptr))return {};
  return std::string(data,data+bytes/sizeof(wchar_t));
}
#else
struct Buffer {Response response; size_t limit;};
size_t Write(char* data,size_t n,size_t count,void* user) noexcept {
  auto& out=*static_cast<Buffer*>(user);
  if(n*count>out.limit-out.response.body.size())return 0;
  try {out.response.body.append(data,n*count);return n*count;}catch(...){return 0;}
}
size_t Headers(char* data,size_t n,size_t count,void* user) noexcept {
  try {
    auto& response=static_cast<Buffer*>(user)->response;
    std::string_view line(data,n*count);
    auto key=line.substr(0,line.find(':'));
    auto read=[&] {
      auto value=line.substr(key.size()+1);
      value.remove_prefix(std::min(value.size(),value.find_first_not_of(" \t")));
      return std::string(value.substr(0,value.find_first_of("\r\n \t")));
    };
    if(key.size()==15 && curl_strnequal(data,"X-Replay-SHA256",15))response.sha256=read();
    if(key.size()==15 && curl_strnequal(data,"X-Replay-Format",15))response.format=read();
    return n*count;
  }catch(...){return 0;}
}
#endif
}

Response Request(std::string url,size_t limit,std::string_view post) {
  const bool tls=url.starts_with("https://");
  if(!tls && !url.starts_with("http://127.0.0.1:") && !url.starts_with("http://localhost:"))
    throw std::invalid_argument("HTTPS required");
  if(url.size()>4096 || url.find_first_of("@\\#")!=url.npos ||
     std::any_of(url.begin(),url.end(),[](unsigned char c){return c<=32 || c>=127;}))
    throw std::invalid_argument("Invalid URL");
  if(post.size()>16*1024*1024)throw std::invalid_argument("Request too large");
#ifdef _WIN32
  std::wstring wide(url.begin(),url.end());
  URL_COMPONENTS parts{};
  parts.dwStructSize=sizeof(parts);
  parts.dwHostNameLength=parts.dwUrlPathLength=DWORD(-1);
  Check(WinHttpCrackUrl(wide.c_str(),0,0,&parts));
  std::wstring host(parts.lpszHostName,parts.dwHostNameLength);
  Handle session(WinHttpOpen(L"EVAC-Community/1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0));
  Check(WinHttpSetTimeouts(session.value,5000,5000,10000,15000));
  Handle conn(WinHttpConnect(session.value,host.c_str(),parts.nPort,0));
  Handle req(WinHttpOpenRequest(conn.value,post.empty()?L"GET":L"POST",parts.lpszUrlPath,
                              nullptr,nullptr,nullptr,tls?WINHTTP_FLAG_SECURE:0));
  DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
  Check(WinHttpSetOption(req.value,WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy)));
  auto bytes=DWORD(post.size());
  Check(WinHttpSendRequest(req.value,post.empty()?nullptr:L"Content-Type: application/json\r\n",
      post.empty()?0:DWORD(-1),bytes?const_cast<char*>(post.data()):nullptr,bytes,bytes,0));
  Check(WinHttpReceiveResponse(req.value,nullptr));
  DWORD code{},size=sizeof(code);
  Check(WinHttpQueryHeaders(req.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&code,&size,nullptr));
  if(code!=200)throw std::runtime_error("HTTP "+std::to_string(code));
  Response r;
  r.sha256=Header(req.value,L"X-Replay-SHA256");
  r.format=Header(req.value,L"X-Replay-Format");
  char block[16384];
  for(;;) {
    DWORD read{};
    Check(WinHttpReadData(req.value,block,sizeof(block),&read));
    if(!read)break;
    Check(read<=limit-r.body.size());
    r.body.append(block,read);
  }
  return r;
#else
  static const auto init=curl_global_init(CURL_GLOBAL_DEFAULT);
  Check(init==CURLE_OK);
  std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> curl(curl_easy_init(),curl_easy_cleanup);
  Check(bool(curl));
  Buffer buffer{{},limit};
  auto set=[&](CURLoption key,auto value){Check(curl_easy_setopt(curl.get(),key,value)==CURLE_OK);};
  set(CURLOPT_URL,url.c_str());
  set(CURLOPT_USERAGENT,"EVAC-Community/1");
  set(CURLOPT_NOSIGNAL,1L);
  set(CURLOPT_CONNECTTIMEOUT,5L);
  set(CURLOPT_TIMEOUT,25L);
  set(CURLOPT_WRITEFUNCTION,Write);
  set(CURLOPT_WRITEDATA,&buffer);
  set(CURLOPT_HEADERFUNCTION,Headers);
  set(CURLOPT_HEADERDATA,&buffer);
  std::unique_ptr<curl_slist,decltype(&curl_slist_free_all)> headers(
      curl_slist_append(nullptr,"Content-Type: application/json"),curl_slist_free_all);
  if(!post.empty()) {
    Check(bool(headers));
    set(CURLOPT_HTTPHEADER,headers.get());
    set(CURLOPT_POSTFIELDSIZE,long(post.size()));
    set(CURLOPT_POSTFIELDS,post.data());
  }
  Check(curl_easy_perform(curl.get())==CURLE_OK);
  long code=0;
  Check(curl_easy_getinfo(curl.get(),CURLINFO_RESPONSE_CODE,&code)==CURLE_OK);
  if(code!=200)throw std::runtime_error("HTTP "+std::to_string(code));
  return std::move(buffer.response);
#endif
}
}
