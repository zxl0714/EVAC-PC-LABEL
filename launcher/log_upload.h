#pragma once
#include "common/paths.h"
#include "launcher/strings.h"
#include <Windows.h>
#include <functional>

namespace cave::launcher::reports {
std::string SendMessageOnly(const fs::path& root,std::string_view game,const fs::path& text,std::string_view message);
struct Session { std::string game; fs::path directory; fs::file_time_type modified; };
std::vector<Session> Recent(const fs::path& root);
void RecordRuntimeFailure(const fs::path& root, std::string_view game);
enum class CloseShortcut { None, Keyboard, Controller };
const char* ShortcutName(CloseShortcut shortcut) noexcept;
void RecordProcessExit(const fs::path& root, std::string_view game, DWORD pid, uint64_t created, DWORD code,
                       CloseShortcut shortcut=CloseShortcut::None) noexcept;
std::string ProcessAtUpload(const Session& session);
fs::path Package(const fs::path& root,const Session& session,std::string_view message);
std::string Upload(std::string endpoint,const fs::path& archive);
std::string UploadFile(const fs::path& root,std::string_view game,const fs::path& path,std::string_view message,
                       const std::function<void(uint64_t,uint64_t)>& progress);
void Show(HWND owner,const fs::path& root,Language language,std::string_view preferred_game={});
void ShowFile(HWND owner,const fs::path& root,Language language,std::string_view game);
}
