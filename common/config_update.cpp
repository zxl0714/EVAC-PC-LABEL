#include "common/config_update.h"
#include "common/paths.h"
#include "common/settings.h"
#ifdef _WIN32
#include "common/windows_publish.h"
#include <system_error>
#include <bcrypt.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <cerrno>
#endif
#include <array>
#include <stdexcept>

namespace cave {
namespace {
std::string Lower(std::string value) {
  for (auto& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  return value;
}
std::string_view Trim(std::string_view value) {
  const auto first=value.find_first_not_of(" \t\r");
  return first==value.npos?std::string_view{}:value.substr(first,value.find_last_not_of(" \t\r")-first+1);
}
}
std::string EditIni(std::string_view before, std::span<const IniEdit> changes) {
  std::string after(before);
  for (const auto& change : changes) {
    if (change.section.empty() || change.key.empty() ||
        change.section.find_first_of("[]\r\n=")!=std::string::npos ||
        change.key.find_first_of("[]=\r\n")!=std::string::npos ||
        Trim(change.section)!=change.section || Trim(change.key)!=change.key ||
        change.value.find_first_of("\r\n\0",0,3)!=std::string::npos)
      throw std::runtime_error("Invalid configuration edit");
    const auto ini=Ini::Parse(after);
    const auto newline=after.find("\r\n")!=after.npos?"\r\n":"\n";
    if (const auto old=ini.Get(change.section,change.key)) {
      size_t start=0;
      for (size_t number=1;number<old->line;++number) start=after.find('\n',start)+1;
      auto end=after.find('\n',start);
      if(change.erase) {
        after.erase(start,(end==after.npos?after.size():end+1)-start);
        continue;
      }
      if(end==after.npos) end=after.size();
      if(end>start && after[end-1]=='\r') --end;
      start=after.find('=',start)+1;
      while(start<end && (after[start]==' ' || after[start]=='\t')) ++start;
      while(end>start && (after[end-1]==' ' || after[end-1]=='\t')) --end;
      after.replace(start,end-start,change.value);
    } else if(!change.erase) {
      size_t start=0,insert=std::string::npos;
      while(start<after.size()) {
        auto end=after.find('\n',start);if(end==after.npos)end=after.size();
        auto line=Trim(std::string_view(after).substr(start,end-start));
        if(start==0 && line.starts_with("\xef\xbb\xbf")){line.remove_prefix(3);line=Trim(line);}
        if(line.size()>=2 && line.front()=='[' && line.back()==']' &&
            Lower(std::string(Trim(line.substr(1,line.size()-2))))==Lower(change.section))
          {insert=end<after.size()?end+1:end;break;}
        start=end<after.size()?end+1:end;
      }
      const auto row=change.key+" = "+change.value+newline;
      if(insert!=after.npos)after.insert(insert,(insert && after[insert-1]!='\n'?std::string(newline):"")+row);
      else {if(!after.empty() && !after.ends_with('\n'))after+=newline;after+=std::string(newline)+"["+change.section+"]"+newline+row;}
    }
  }
  (void)Ini::Parse(after);
  return after;
}
#ifdef __linux__
void PublishIniFile(const fs::path& config,std::optional<std::string_view> before,std::string_view text) {
  struct Fd {
    int value;
    ~Fd(){if(value>=0)close(value);}
  };
  Fd directory{open(config.parent_path().c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC)};
  if(directory.value<0 || flock(directory.value,LOCK_EX))
    throw std::runtime_error("Cannot lock the configuration directory");
  auto unchanged=[&]{return before?Ini::ReadText(config)==*before:!fs::exists(config);};
  if(!unchanged())throw std::runtime_error("config.ini changed before saving");
  auto temporary=config.string()+".pending-XXXXXX";
  Fd file{mkostemp(temporary.data(),O_CLOEXEC)};
  if(file.value<0)throw std::runtime_error("Cannot create temporary configuration");
  struct Pending { const std::string& path; ~Pending(){unlink(path.c_str());} } pending{temporary};
  while(!text.empty()) {
    const auto count=write(file.value,text.data(),text.size());
    if(count<0 && errno==EINTR)continue;
    if(count<=0)throw std::runtime_error("Cannot write temporary configuration");
    text.remove_prefix(static_cast<std::size_t>(count));
  }
  if(fsync(file.value) || !unchanged() ||
      renameat2(AT_FDCWD,temporary.c_str(),AT_FDCWD,config.c_str(),before?0:RENAME_NOREPLACE))
    throw std::runtime_error("Cannot publish configuration");
}
#endif
void UpdateIniFile(const fs::path& config, std::optional<std::string_view> before, std::span<const IniEdit> changes) {
  const auto original=before.value_or(std::string_view{});
  const auto after=EditIni(original,changes);
  const auto unchanged=[&] {return before?Ini::ReadText(config)==*before:!fs::exists(config);};
  if(!unchanged())
    throw std::runtime_error("config.ini has changed. Refresh the launcher before saving again.");
  if(after==original)return;
#ifdef _WIN32
  std::array<unsigned char,16> nonce{};
  if(BCryptGenRandom(nullptr,nonce.data(),ULONG(nonce.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
    throw std::runtime_error("Cannot create configuration transaction");
  std::wstring suffix;
  for(auto byte:nonce)suffix+=std::to_wstring(byte)+L"-";
  const auto temporary=fs::path(config.native()+L".pending-"+suffix);
  HANDLE file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot create configuration transaction");
  struct Pending {
    fs::path path;
    ~Pending(){if(!path.empty())DeleteFileW(path.c_str());}
  } pending{temporary};
  DWORD written{};
  const bool okay=WriteFile(file,after.data(),DWORD(after.size()),&written,nullptr) && written==after.size() && FlushFileBuffers(file);
  CloseHandle(file);
  if(!okay) throw std::runtime_error("Cannot save config.ini");
  const DWORD error = PublishWindowsPath(temporary, config, before.has_value(), [&] {
    if(!unchanged()) throw std::runtime_error("config.ini changed while saving. Refresh and retry.");
  });
  if(error != ERROR_SUCCESS) {
    throw std::system_error(static_cast<int>(error), std::system_category(), "Cannot replace config.ini");
  }
  pending.path.clear();
#else
  PublishIniFile(config,before,after);
#endif
}
void UpdateConfig(const fs::path& root, std::string_view before, std::span<const IniEdit> changes) {
  UpdateIniFile(EnsureConfig(root),before,changes);
}
bool IsArcadeRomFile(std::string_view game,const fs::path& file) {
  const bool named=game=="donpachi" ? Lower(Utf8(file.filename()))=="donpachi.zip"
                                    : (game=="dodonpachi" || game=="esprade-arcade") && Lower(Utf8(file.extension()))==".zip";
  return named && fs::is_regular_file(file);
}
void SetDataDirectory(const fs::path& root,const Game& game,const fs::path& requested) {
  const auto data=fs::canonical(requested);
  const auto extension=Lower(Utf8(data.extension()));
  const bool ps2_disc=game.backend=="ps2" && fs::is_regular_file(data) &&
      (extension==".iso" || extension==".chd");
  if (!fs::is_directory(data) && !ps2_disc && !IsArcadeRomFile(game.id,data)) throw std::runtime_error("Select a game-data directory or a supported game image");
  ValidateOutputs(Paths(root,game.id,data));
  const auto config=EnsureConfig(root);
  const auto before=Ini::ReadText(config);
  const auto base=fs::canonical(root);
  const auto relative=data.lexically_relative(base);
  // A local import must stay local even if there is another global library.
  const auto value=Utf8(Within(data,base) && !(relative==FromUtf8(game.data_dir) &&
      Ini::Parse(before).Get("collection","game_data_root"))?relative:data);
  if (value.find_first_of("\r\n")!=value.npos) throw std::runtime_error("Invalid INI directory value");
  const auto section="game."+std::string(game.id);
  const std::array edits{IniEdit{section,"data_dir",value}};
  UpdateConfig(root,before,edits);
}
}  // namespace cave
