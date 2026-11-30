#pragma once
#include "launcher/update_check.h"
#include "launcher/strings.h"
#include <QTimer>

class QWidget;
namespace cave::launcher::update {
class LinuxUpdater final : public QObject {
public:
    LinuxUpdater(QWidget* parent,const fs::path& root,const Language& language,std::function<bool()> canPrompt);
    bool Visible() const;
    void Refresh() {refresh_=0;}
    void Show();
private:
    void Tick();
    void SaveState();
    QWidget* window_;
    fs::path root_;
    const Language& language_;
    std::function<bool()> canPrompt_;
    State state_;
    std::optional<Request> check_,download_;
    std::optional<Release> ready_;
    std::string failedTag_;
    int64_t refresh_{},retry_{};
    bool enabled_{},installable_{},dialogOpen_{};
    QTimer timer_;
};
}
