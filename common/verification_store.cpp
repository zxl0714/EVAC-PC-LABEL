#include "common/verification_store.h"
#include "common/ini.h"
#include "common/paths.h"
#include "common/settings.h"
#include <fstream>
#include <sstream>

namespace cave {
namespace verification {
namespace {
constexpr std::string_view Header="EVAC file verification 1\n";
constexpr size_t MaxEntries=8192, MaxBytes=MaxEntries*130+128;
bool Hex(std::string_view value) {
  return value.size()==64 && value.find_first_not_of("0123456789abcdef")==value.npos;
}
}
std::map<std::string,std::string> Load(const fs::path& file) {
  std::map<std::string,std::string> result;
  std::error_code error;
  const auto size=fs::file_size(file,error);
  if(error || size>MaxBytes || size<Header.size()+65)return result;
  std::ifstream input(file,std::ios::binary);
  std::string bytes(size,'\0');
  if(!input.read(bytes.data(),std::streamsize(size)) || !bytes.starts_with(Header))return result;
  const auto body=std::string_view(bytes).substr(0,bytes.size()-65);
  if(bytes.back()!='\n' || DigestText(body)!=std::string_view(bytes).substr(bytes.size()-65,64))return result;
  std::istringstream lines(std::string(body.substr(Header.size())));
  std::string line;
  while(std::getline(lines,line)) {
    if(line.size()!=129 || line[64]!=' ' || !Hex(std::string_view(line).substr(0,64)) ||
       !Hex(std::string_view(line).substr(65)) || result.size()>=MaxEntries)return {};
    if(!result.emplace(line.substr(0,64),line.substr(65)).second)return {};
  }
  return result;
}

std::string Merge(const fs::path& file,const Digests& pending) {
  auto merged=Load(file);
  for(const auto& [key,value]:pending)merged[key]=value;
  if(merged.size()>MaxEntries)merged=pending;
  if(merged.size()>MaxEntries)return {};
  std::string text(Header);
  for(const auto& [key,value]:merged)text+=key+' '+value+'\n';
  text+=DigestText(text)+'\n';
  return text;
}
}  // namespace verification
VerificationCache::VerificationCache(const fs::path& requested_root) {
  try {
    const auto root=fs::weakly_canonical(fs::absolute(requested_root));
    directory_=DataChild(root,"user-data/cache");
    path_=DataChild(root,"user-data/cache/verification-v1.txt");
    if(path_!=directory_/"verification-v1.txt")throw std::runtime_error("Verification cache file redirects elsewhere");
    const auto ini=Ini::Load(ConfigPath(root));
    for(const auto& game:Catalogue()) {
      const auto data=Resolve(root,ini.DataDirectory(game));
      if(Within(directory_,data) || Within(data,directory_))throw std::runtime_error("Verification cache overlaps game data");
    }
    entries_=verification::Load(path_);
  } catch(...) {directory_.clear();path_.clear();}
}
VerificationCache::~VerificationCache(){Flush();}
std::string VerificationCache::Digest(const fs::path& file) {
  const auto size=fs::file_size(file);
  auto digest=DigestRange(file,0,size);
  if(fs::file_size(file)!=size)throw std::runtime_error("File size changed during verification");
  return digest;
}
std::string FileDigest(const fs::path& file,VerificationCache* cache){return cache?cache->Digest(file):Sha256(file);}
std::string FileDigestRange(const fs::path& file,uint64_t offset,uint64_t bytes,VerificationCache* cache) {
  return cache?cache->DigestRange(file,offset,bytes):Sha256Range(file,offset,bytes);
}
}
