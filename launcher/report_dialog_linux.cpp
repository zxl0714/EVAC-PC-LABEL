#include "launcher/reports_linux.h"
#include "launcher/data_report.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace cave::launcher::reports {
namespace {
struct Result { std::string id; QString error; };
class UploadDialog final : public QDialog {
public:
    UploadDialog(QWidget* parent,const fs::path& root,Language language,std::string_view game,bool files,
                 std::vector<LogSession> sessions)
        :QDialog(parent),root_(root),language_(language),game_(game),files_(files),sessions_(std::move(sessions)) {
        setWindowTitle(T(files ? L"上传文件" : L"上传日志"));
        resize(500,280);
        auto* layout=new QVBoxLayout(this);
        layout->addWidget(new QLabel(files ? QString::fromStdString(std::string(FindLauncherGame(game).name))
                                            : T(L"游玩记录")));
        auto* top=new QHBoxLayout;
        layout->addLayout(top);
        if (files) {
            filePath_.setReadOnly(true);
            top->addWidget(&filePath_,1);
            browse_.setText(T(L"选择文件…"));
            connect(&browse_,&QPushButton::clicked,this,[this]{
                const auto file=QFileDialog::getOpenFileName(this,T(L"选择文件…"),initialDir_);
                if (file.isEmpty()) return;
                filePath_.setText(file); fileUpload_.reset(); note_.setEnabled(true);
                status_.clear(); send_.setEnabled(true);
            });
            initialDir_=QString::fromStdString(Resolve(root,Ini::Load(ConfigPath(root)).DataDirectory(FindLauncherGame(game))).string());
            send_.setEnabled(false);
        } else {
            int initial=-1;
            for (const auto& session : sessions_) {
                const auto date=std::chrono::file_clock::to_sys(session.modified);
                const auto local=QDateTime::fromSecsSinceEpoch(std::chrono::system_clock::to_time_t(date));
                if (initial<0 && session.game==game) initial=runs_.count();
                runs_.addItem(QString::fromStdString(std::string(FindLauncherGame(session.game).name))+
                              "  ·  "+local.toString("yyyy-MM-dd  HH:mm:ss"));
            }
            if (initial>=0) runs_.setCurrentIndex(initial);
            top->addWidget(&runs_,1);
            browse_.setText(T(L"查看本地日志"));
            connect(&browse_,&QPushButton::clicked,this,[this]{
                QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(sessions_.at(runs_.currentIndex()).path.string())));
            });
        }
        top->addWidget(&browse_);
        layout->addWidget(new QLabel(T(L"问题描述（选填）")));
        layout->addWidget(&note_,1);
        status_.setTextFormat(Qt::PlainText);
        status_.setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
        status_.setWordWrap(true);
        layout->addWidget(&status_);
        auto* buttons=new QHBoxLayout;
        buttons->addStretch(); buttons->addWidget(&close_); buttons->addWidget(&send_); layout->addLayout(buttons);
        close_.setText(T(L"取消")); send_.setText(T(L"上传")); send_.setDefault(true);
        connect(&close_,&QPushButton::clicked,this,[this]{reject();});
        connect(&send_,&QPushButton::clicked,this,[this]{
            if (!id_.empty()) { QApplication::clipboard()->setText(QString::fromStdString(id_)); return; }
            try { Start(); } catch (const std::exception& e) { status_.setText(QString::fromUtf8(e.what())); }
        });
        connect(&work_,&QFutureWatcher<Result>::finished,this,[this]{
            const auto result=work_.result();
            busy_=false;
            if (cancel_ && result.id.empty()) { QDialog::reject(); return; }
            close_.setEnabled(true); send_.setEnabled(true);
            if (!result.error.isEmpty()) {
                status_.setText(T(L"上传失败，可重试")+"\n"+result.error);
                runs_.setEnabled(true); browse_.setEnabled(true); note_.setEnabled(!fileUpload_);
                return;
            }
            id_=result.id;
            status_.setText(T(L"已上传，编号：")+QString::fromStdString(id_));
            send_.setText(T(L"复制编号")); close_.setText(T(L"关闭"));
        });
    }
    ~UploadDialog() override { cancel_=true; work_.waitForFinished(); }
    void reject() override {
        if (!busy_) { QDialog::reject(); return; }
        if (files_) { cancel_=true; close_.setEnabled(false); status_.setText(T(L"正在取消上传…")); }
    }
private:
    QString T(std::wstring_view key) const { return QString::fromWCharArray(Translate(language_,key)); }
    void Start() {
        const auto note=note_.toPlainText().toStdString();
        LogSession run;
        if (files_) {
            if (!fileUpload_) fileUpload_=std::make_unique<LinuxFileUpload>(root_,game_,filePath_.text().toStdString(),note);
        } else run=sessions_.at(runs_.currentIndex());
        busy_=true; cancel_=false;
        runs_.setEnabled(false); browse_.setEnabled(false); note_.setEnabled(false); send_.setEnabled(false);
        close_.setEnabled(files_); status_.setText(T(files_ ? L"正在上传…" : L"正在打包并上传…"));
        work_.setFuture(QtConcurrent::run([this,run,note]() -> Result {
            try {
                if (!files_) return {SendLog(root_,run,note),{}};
                return {fileUpload_->Send(cancel_,[this](uint64_t sent,uint64_t total){
                    const int percent=static_cast<int>(sent*100/total);
                    QMetaObject::invokeMethod(this,[this,percent]{
                        if (busy_ && !cancel_) status_.setText(T(L"正在上传…")+QStringLiteral(" %1%").arg(percent));
                    },Qt::QueuedConnection);
                }),{}};
            } catch (const std::exception& e) { return {{},QString::fromUtf8(e.what())}; }
        }));
    }
    fs::path root_;
    Language language_;
    std::string game_,id_;
    bool files_,busy_{};
    std::vector<LogSession> sessions_;
    QString initialDir_;
    QComboBox runs_;
    QLineEdit filePath_;
    QPushButton browse_,close_,send_;
    QPlainTextEdit note_;
    QLabel status_;
    std::unique_ptr<LinuxFileUpload> fileUpload_;
    QFutureWatcher<Result> work_;
    std::atomic_bool cancel_{false};
};
}

void ShowUpload(QWidget* owner,const fs::path& root,Language language,std::string_view preferred,bool files) {
    auto sessions=files ? std::vector<LogSession>{} : RecentSessions(root);
    if(!files && !preferred.empty() &&
       std::ranges::none_of(sessions,[&](const auto& run){return run.game==preferred;})) {
        RecordLaunchFailure(root,preferred,DataReport(root,preferred));
        sessions=RecentSessions(root);
    }
    if (!files && sessions.empty()) {
        QMessageBox::information(owner,QString::fromWCharArray(Translate(language,L"上传日志")),
                                 QString::fromWCharArray(Translate(language,L"还没有游玩日志")));
        return;
    }
    UploadDialog(owner,root,language,preferred,files,std::move(sessions)).exec();
}
}
