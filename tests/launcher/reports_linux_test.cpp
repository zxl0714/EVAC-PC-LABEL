#include "launcher/reports_linux.h"
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QLineEdit>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <iostream>

using namespace cave;
using namespace cave::launcher;
using namespace cave::launcher::reports;
namespace {
QPushButton* Button(QWidget* dialog,const QString& text) {
    for (auto* button : dialog->findChildren<QPushButton*>())
        if (button->text()==text && button->isEnabled()) return button;
    return nullptr;
}
std::string Dialog(const fs::path& root, const std::string& game, bool files) {
    bool chose=false, sent=false;
    QString id;
    QTimer driver;
    QObject::connect(&driver,&QTimer::timeout,[&]{
        auto* dialog=QApplication::activeModalWidget();
        if (!dialog) return;
        static unsigned ticks{};
        if (++ticks==200) {
            std::cerr<<"Dialog did not finish: "<<dialog->windowTitle().toStdString()<<"\n";
            for (auto* label:dialog->findChildren<QLabel*>()) std::cerr<<label->text().toStdString()<<"\n";
            for (auto* button:dialog->findChildren<QPushButton*>()) std::cerr<<button->text().toStdString()<<" "<<button->isEnabled()<<"\n";
            std::exit(4);
        }
        if (auto* picker=qobject_cast<QFileDialog*>(dialog)) {
            picker->setDirectory(QString::fromStdString(root.string()));
            if (auto* name=picker->findChild<QLineEdit*>("fileNameEdit")) {
                name->setText("player file.bin");
                QMetaObject::invokeMethod(picker,"accept");
            }
            return;
        }
        if (auto* copy=Button(dialog,"Copy ID")) {
            copy->click();
            id=QApplication::clipboard()->text();
            Button(dialog,"Close")->click();
        } else if (files && !chose) {
            if (auto* select=Button(dialog,QString::fromUtf8("Choose file…"))) {
                chose=true;
                QTimer::singleShot(0,select,&QPushButton::click);
            }
        } else if (!sent) {
            if (auto* submit=Button(dialog,"Upload")) {
                dialog->findChild<QPlainTextEdit*>()->setPlainText("fixture note");
                sent=true; submit->click();
            }
        }
    });
    driver.start(30);
    ShowUpload(nullptr,root,Language::English,game,files);
    if (id.isEmpty()) throw std::runtime_error("Report ID unavailable");
    return id.toStdString();
}
}

int main(int argc,char** argv) {
    if (argc!=4) return 2;
    try {
        const std::string operation=argv[1],game=argv[3];
        const fs::path root=argv[2];
        if (operation=="sessions") {
            for(const auto& s:RecentSessions(root)) std::cout<<s.game<<" "<<s.path.filename().string()<<"\n";
        } else if (operation=="message") {
            std::cout<<SendMessageOnly(root,game,root/"feedback.txt","fixture note")<<"\n";
        } else if (operation=="logs" || operation=="file") {
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
            QApplication app(argc,argv);
            std::cout<<Dialog(root,game,operation=="file")<<"\n";
        } else {
            LinuxFileUpload file(root,game,root/"player file.bin","fixture note");
            std::atomic_bool cancel{};
            const auto progress=[&](uint64_t sent,uint64_t total){
                if (operation=="cancel" && sent && sent<total) cancel=true;
            };
            if (operation=="retry") {
                try { file.Send(cancel,progress); return 3; }
                catch(const RequestError& error) { if (!error.retryable) throw; }
            }
            std::cout<<file.Send(cancel,progress)<<"\n";
        }
        return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
}
