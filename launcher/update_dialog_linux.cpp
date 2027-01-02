#include "launcher/update_dialog_linux.h"
#include "launcher/linux_update.h"
#include "common/paths.h"
#include "common/settings.h"
#include <QApplication>
#include <QFutureWatcher>
#include "dialogs.h"
#include <QDesktopServices>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QUrl>
#include <QtConcurrent>
#include <cstdio>

namespace cave::launcher::update {
LinuxUpdater::LinuxUpdater(QWidget* parent,const fs::path& root,const Language& language,std::function<bool()> canPrompt)
    :QObject(parent),window_(parent),root_(root),language_(language),canPrompt_(std::move(canPrompt)) {
    installable_=PackagedInstallation(root_,EVAC_PACKAGE_VERSION);
    state_=Load(root_);
    connect(&timer_,&QTimer::timeout,this,[this]{
        try {Tick();} catch(const std::exception& e){std::fprintf(stderr,"Update: %s\n",e.what());}
    });
    timer_.start(500);
}
bool LinuxUpdater::Visible() const {
    return enabled_ && state_.latest && Newer(EVAC_PACKAGE_VERSION,*state_.latest);
}
void LinuxUpdater::SaveState() {
    try {Save(root_,state_);} catch(const std::exception& e){std::fprintf(stderr,"Update cache: %s\n",e.what());}
}
void LinuxUpdater::Tick() {
    if(dialogOpen_) return;
    const auto now=Now();
    if(now>=refresh_) {
        refresh_=now+15*60;
        enabled_=Enabled(Ini::Load(ConfigPath(root_)));
        if(enabled_ && !check_ && Due(state_,now)) check_.emplace();
        window_->update();
    }
    if(check_) if(auto result=check_->Poll()) {
        check_.reset();Apply(state_,*result,now);SaveState();window_->update();
    }
    if(download_) if(auto result=download_->Poll()) {
        download_.reset();
        if(result->okay) {ready_=result->release;failedTag_.clear();}
        else {failedTag_=result->release->tag;retry_=now+300;std::fprintf(stderr,"Update download: %s\n",result->error.c_str());}
        window_->update();
    }
    if(!Visible() || !canPrompt_() || QApplication::activeModalWidget()) return;
    const auto& release=*state_.latest;
    const bool downloadable=installable_ && TrustedProgram(release);
    const bool pending=downloadable &&
        !(ready_ && ready_->tag==release.tag && ready_->program==release.program);
    if(pending && !download_ && now>=retry_) {
        download_.emplace([root=root_,release] {
            try {DownloadProgram(root,release);return Result{true,release,{}};}
            catch(const std::exception& e){return Result{false,release,e.what()};}
        });
    }
    if(!check_ && ShouldNotify(state_,EVAC_PACKAGE_VERSION) && (!downloadable || failedTag_==release.tag) &&
       window_->isActiveWindow() && !window_->isMinimized()) Show();
}
void LinuxUpdater::Show() {
    if(dialogOpen_ || !Visible() || !canPrompt_()) return;
    dialogOpen_=true;
    struct Reset {bool& flag;~Reset(){flag=false;}} reset{dialogOpen_};
    const auto release=*state_.latest;
    const bool ready=installable_ && ready_ && ready_->tag==release.tag && ready_->program==release.program;
    const auto trKey=[&](std::wstring_view key){return QString::fromWCharArray(Translate(language_,key));};
    const auto style=window_->property("dialogStyle").toString();
    auto warning=[&](const QString& message){
        Notice problem(window_,style,window_->windowTitle(),message);
        problem.add(trKey(L"关闭"));
        problem.exec();
    };
    Notice prompt(window_,style,trKey(ready?L"可更新到 ":L"发现新版本 ")+QString::fromStdString(release.tag),
        trKey(ready?L"重启启动器以安装更新。":L"发布页提供更新说明和下载。")+"\n\n"+QString::fromStdString(release.notes));
    auto* action=prompt.add(ready?trKey(L"重启并更新"):trKey(L"打开发布页"),true);
    prompt.add(trKey(L"取消"));
    prompt.exec();
    if(!ready) {state_.notified.insert(release.tag);SaveState();}
    if(prompt.clickedButton()!=action) return;
    if(!ready) {QDesktopServices::openUrl(QUrl(QString::fromStdString(release.url)));return;}
    struct Installing final:QDialog {
        using QDialog::QDialog;
        void reject() override {} // Do not interrupt the file replacement.
    } working(window_,Qt::Dialog|Qt::FramelessWindowHint);
    working.setObjectName("preferences");
    working.setStyleSheet(style);
    working.setMinimumWidth(380);
    auto* layout=new QVBoxLayout(&working);
    layout->addWidget(new QLabel(trKey(L"重启并更新")));
    auto* progress=new QProgressBar;
    progress->setRange(0,0);
    layout->addWidget(progress);
    QFutureWatcher<QString> worker;
    connect(&worker,&QFutureWatcher<QString>::finished,&working,&QDialog::accept);
    worker.setFuture(QtConcurrent::run([root=root_,release] {
        try {InstallProgram(root,release);return QString{};}
        catch(const std::exception& e){return QString::fromUtf8(e.what());}
    }));
    working.exec();
    const auto error=worker.result();
    if(!error.isEmpty()) {
        warning(error);
        return;
    }
    const auto program=QString::fromStdString((root_/"EVAC PC LABEL").string());
    if(!QProcess::startDetached(program,{},QString::fromStdString(root_.string()))) {
        warning(QObject::tr("Update installed. Reopen %1.").arg(program));
    }
    window_->close();
}
}
