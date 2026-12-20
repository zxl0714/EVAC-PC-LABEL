#pragma once
#include "launcher/report_transfer.h"
#include "launcher/strings.h"

class QWidget;
namespace cave::launcher::reports {
std::string SendMessageOnly(const fs::path& root,std::string_view game,const fs::path& text,std::string_view message);
struct LogSession {
    std::string game;
    fs::path path;
    fs::file_time_type modified;
};
std::vector<LogSession> RecentSessions(const fs::path& root);
void RecordLaunchFailure(const fs::path& root, std::string_view game, std::string_view error);
std::string SendLog(const fs::path& root, const LogSession& session, std::string_view note);
class LinuxFileUpload : private FileTransfer {
public:
    LinuxFileUpload(const fs::path& root, std::string_view game, const fs::path& file, std::string_view note);
    std::string Send(const std::atomic_bool& cancel, const UploadProgress& progress);
private:
    std::string endpoint_, token_;
};
void ShowUpload(QWidget* owner, const fs::path& root, Language language, std::string_view preferred, bool files);
}
