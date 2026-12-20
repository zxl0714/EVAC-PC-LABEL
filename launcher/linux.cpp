#include "launcher/log_retention.h"
#include "common/config_update.h"
#include "launcher/update_dialog_linux.h"
#include "launcher/linux_update.h"
#include "launcher/xbox_import.h"
#include "launcher/reports_linux.h"
#include "launcher/input_settings.h"
#include "launcher/qt_binding_key.h"
#include "launcher/external_game_exit_linux.h"
#include "launcher/ps4_import.h"
#include "common/paths.h"
#include "common/title_update.h"
#include <algorithm>
#include "common/settings.h"
#include "arcade_recomp.h"
#include "library_scan.h"
#include "online_catalogue.h"
#include "ps2_save.h"
#include "big_picture.h"
#include "game_library.h"
#include "preferences.h"
#include "strings.h"
#include "common/controller_bindings.h"
#include <functional>
#include "library_view.h"
#include "sdoj_recomp.h"
#include "player_backup.h"
#include <QDropEvent>
#include <QMimeData>
#include "common/verification_cache.h"
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include "dialogs.h"
#include <QFileInfo>
#include <QDialogButtonBox>
#include <QLabel>
#include <QProgressBar>
#include <QPromise>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <atomic>
#include <QFutureWatcher>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>

#include <QMouseEvent>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QShortcut>
#include <QScopeGuard>
#include <QTimer>
#include <QtConcurrent>
#include <QUrl>
#include <QWheelEvent>
#include <unistd.h>
#include <signal.h>
#include <sys/prctl.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using namespace cave;

fs::path Runtime(const fs::path& root, const Game& game) {
    auto path = root / FromUtf8(game.executable);
    return path.replace_extension();
}

fs::path LaunchRuntime(const fs::path& root,const Game& game,const GamePaths& paths) {
    if(!game.title_update)return Runtime(root,game);
    VerificationCache verification(root);
    InstallTitleUpdate(game,paths.data,&verification);
    if(std::ranges::any_of(game.title_update->patches,[&](const auto& patch) {
        return fs::exists(DataChild(paths.data,patch.file.path));
    })) {
        auto updated=root/FromUtf8(game.title_update->executable);
        return updated.replace_extension();
    }
    return Runtime(root,game);
}

struct Command {
    fs::path directory;
    std::vector<std::string> arguments;
    std::string controllerConfig{},communityContext{};
    bool externalSdoj=false;
    bool arcadeWindow=false;
    std::unique_ptr<launcher::ExternalGameExit> externalExit{};
    std::unique_ptr<GameSession> externalSession{};
    std::vector<char*> Argv() {
        std::vector<char*> argv;
        for (auto& argument : arguments) argv.push_back(argument.data());
        argv.push_back(nullptr);
        return argv;
    }
};
std::string ControllerEnvironment(const Ini& ini,std::string_view game) {
    const auto hint=ControllerMappingHint(ini,game);
    const char* inherited=std::getenv("SDL_GAMECONTROLLERCONFIG");
    if(hint.empty() || !inherited || !*inherited)return hint;
    return std::string(inherited)+'\n'+hint;
}

Command LaunchCommand(const fs::path& root,const Game& game,std::string_view profile,const fs::path& data={},unsigned dpi=96,std::string_view watch={}) {
    const auto* arcade=launcher::FindArcadeRecomp(game.id);
    if(!arcade && game.backend!="external" && !PackageIncludesGame(root,game.id))
        throw std::runtime_error("This build does not include this game");
    const auto config=Ini::Load(EnsureConfig(root));
    if(const auto* provider=launcher::NativeChoice(launcher::nativeRegistry.providers,config,game.id,game.backend=="external")) {
        if(profile!="default")throw std::runtime_error("External provider uses its own saves, --profile is not supported");
        Command command;
        command.externalSession=std::make_unique<GameSession>(root);
        const auto launch=launcher::InspectNative(*provider,root,data.empty()?config.DataDirectory(game):data,!data.empty(),&config);
        command.directory=launch.program.parent_path();
        command.communityContext=launcher::ProviderSession(*provider,config,root,watch);
        command.arguments.push_back(launch.program.string());
        command.externalExit=launcher::ExternalGameExit::Create(config,game.id);
        if(!launch.argument.empty()) {
            ValidateOutputs(Paths(root,game.id,launch.data,profile));
            command.arguments.push_back(launch.argument);
        }
        if(provider->id=="cerroverb.futari" || provider->id=="cerroverb.espgaluda2") {
            const auto* follow=config.Get("game."+std::string(game.id),"cerroverb_display");
            if(follow && follow->text=="true") {
                const auto video=ResolveSettings(config,game.id);
                const auto scale=dpi?dpi:96u;
                const auto logical=[scale](unsigned px){return std::to_string((px*96u+scale/2)/scale);};
                command.arguments.push_back(video.fullscreen?"--fullscreen=true":"--fullscreen=false");
                if(!video.fullscreen) {
                    command.arguments.push_back("--window_width="+logical(video.window_width));
                    command.arguments.push_back("--window_height="+logical(video.window_height));
                }
                command.arguments.push_back(video.vsync?"--renut_vsync=true":"--renut_vsync=false");
            }
        }
        return command;
    }
    if(!watch.empty())throw std::runtime_error("No registered replay player selected");
    const bool eandis=game.id=="sdoj" && launcher::ReadSdojRecomp(config);
    if(arcade || eandis) {
        Command command;
        // Built-in runtimes acquire this lock themselves. External programs do not.
        command.externalSession=std::make_unique<GameSession>(root);
        const auto spec=eandis ? launcher::PrepareSdojRecomp(root,config,data,dpi,profile)
                               : launcher::PrepareArcadeRecomp(*arcade,root,config,profile,data);
        if(arcade)launcher::SetArcadeFullscreen(spec,ResolveSharedSettings(config).fullscreen);
        else command.controllerConfig=ControllerEnvironment(config,game.id);
        command.externalSdoj=eandis;
        command.arcadeWindow=arcade!=nullptr;
        command.directory=spec.executable.parent_path();
        command.arguments.push_back(spec.executable.string());
        command.externalExit=launcher::ExternalGameExit::Create(config,game.id);
        command.arguments.insert(command.arguments.end(),spec.arguments.begin(),spec.arguments.end());
        return command;
    }
    if(!game.integrated || game.coming_soon)throw std::runtime_error("Game runtime is unavailable");
    const auto paths=Paths(root,game.id,data.empty()?config.DataDirectory(game):data,
                           launcher::LaunchProfile(root,config,game,profile,data));
    ValidateOutputs(paths);
    return {root,{LaunchRuntime(root,game,paths).string(),"--collection_root="+root.string(),
        "--game_id="+std::string(game.id),"--launch_contract=1",
        "--game_data_root="+paths.data.string(),"--user_data_root="+paths.profile.string()},ControllerEnvironment(config,game.id)};
}

void StartProcess(QProcess& child,const Command& command) {
    QStringList args;
    for(size_t i=1;i<command.arguments.size();++i)args<<QString::fromStdString(command.arguments[i]);
    child.setWorkingDirectory(QString::fromStdString(command.directory.string()));
    auto env=QProcessEnvironment::systemEnvironment();
    if(!command.communityContext.empty())env.insert("EVAC_COMMUNITY_V1",QString::fromStdString(command.communityContext));
    if(!command.controllerConfig.empty())
        env.insert("SDL_GAMECONTROLLERCONFIG",QString::fromStdString(command.controllerConfig));
    // The SDL2 arcade ports can use XWayland for their window on a Wayland desktop.
    if(command.externalExit && command.arcadeWindow && env.contains("WAYLAND_DISPLAY") && !env.contains("SDL_VIDEODRIVER"))
        env.insert("SDL_VIDEODRIVER","x11");
    child.setProcessEnvironment(env);
    if(command.externalSession) {
        const auto parent=getpid();
        child.setChildProcessModifier([parent] {
            prctl(PR_SET_PDEATHSIG,SIGTERM);
            if(getppid()!=parent)_exit(1);
        });
    } else child.setChildProcessModifier({});
    child.start(QString::fromStdString(command.arguments.front()),args);
}

int RunExternal(Command& command) {
    std::unique_ptr<launcher::MenuController> controller;
    if(command.externalExit && command.externalExit->UsesController()) {
        try { controller=std::make_unique<launcher::MenuController>(); }
        catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());}
    }
    QProcess child;
    child.setProcessChannelMode(QProcess::ForwardedChannels);
    child.setInputChannelMode(QProcess::ForwardedInputChannel);
    StartProcess(child,command);
    if(!child.waitForStarted(-1))throw std::runtime_error(child.errorString().toStdString());
    while(child.state()==QProcess::Running) {
        if(command.externalExit)command.externalExit->Poll(child.processId(),controller.get());
        child.waitForFinished(command.externalExit?16:-1);
    }
    return child.exitStatus()==QProcess::NormalExit?child.exitCode():128+child.exitCode();
}

using namespace cave::launcher;

struct Options {
    fs::path root=fs::canonical("/proc/self/exe").parent_path(), data;
    std::string game,profile="default",selection,watch;
    bool big_picture{};
    fs::path preview;
    std::optional<Language> language;
};

Options Arguments(int argc,char** argv) {
    Options options;
    for(int i=1;i<argc;++i) {
        const std::string_view key=argv[i];
        if(key=="--big-picture") {options.big_picture=true;continue;}
        if(++i==argc)throw std::runtime_error("Expected a value after "+std::string(key));
        const std::string value=argv[i];
        if(key=="--root") options.root=fs::canonical(FromUtf8(value));
        else if(key=="--render-preview") options.preview=FromUtf8(value);
        else if(key=="--language") options.language=ParseLanguage(value);
        else if(key=="--game") options.game=value;
        else if(key=="--profile") options.profile=value;
        else if(key=="--watch") options.watch=value;
        else if(key=="--select") options.selection=value;
        else if(key=="--data-dir") options.data=FromUtf8(value);
        else throw std::runtime_error("Unknown launcher option: "+std::string(key));
    }
    if(!options.watch.empty() && (options.game.empty() || options.profile!="default" ||
       !options.preview.empty() || !options.data.empty()))throw std::runtime_error("Invalid playback arguments");
    if(options.game.empty() && !options.data.empty())throw std::runtime_error("--data-dir requires --game");
    if(!options.game.empty() && (options.big_picture || !options.selection.empty()))
        throw std::runtime_error("--big-picture and --select open the graphical launcher");
    return options;
}


QString Label(std::wstring_view text) {
    return QString::fromWCharArray(text.data(),qsizetype(text.size()));
}

class CopyDialog final : public QDialog {
public:
    CopyDialog(QWidget* parent,Language language) : QDialog(parent),
        cancelling(Label(Translate(language,L"正在取消复制，请稍候…"))) {
        setWindowFlag(Qt::FramelessWindowHint);
        setObjectName("preferences");
        setStyleSheet(parent->property("dialogStyle").toString());
        setWindowTitle(Label(Translate(language,L"复制到合集")));
        auto* layout=new QVBoxLayout(this);
        label.setText(Label(Translate(language,L"正在复制并校验数据… ")));
        layout->addWidget(&label);layout->addWidget(&progress);layout->addWidget(&buttons);
        progress.setRange(0,0);
        buttons.addButton(Label(Translate(language,L"取消")),QDialogButtonBox::RejectRole);
        connect(&buttons,&QDialogButtonBox::rejected,this,&CopyDialog::reject);
        setMinimumWidth(360);
    }
    void Run(const std::function<void(const CopyProgress&,const std::atomic_bool&)>& copy) {
        QFutureWatcher<QString> work;
        connect(&work,&QFutureWatcher<QString>::progressValueChanged,this,[this](int value) {
            progress.setRange(0,100);progress.setValue(value);
        });
        connect(&work,&QFutureWatcher<QString>::finished,this,&QDialog::accept);
        auto future=QtConcurrent::run([&](QPromise<QString>& result) {
            result.setProgressRange(0,100);
            try {
                auto report=[&](uint64_t copied,uint64_t total) {
                    if(total)result.setProgressValue(int(100.*copied/total));
                };
                copy(report,cancelled);
                result.addResult(QString{});
            } catch(const std::exception& error) { result.addResult(QString::fromUtf8(error.what())); }
        });
        work.setFuture(future);
        exec();
        future.waitForFinished();
        const auto message=future.result();
        if(!message.isEmpty() && !(cancelled && (message=="Game-data copy cancelled" || message=="Extraction cancelled.")))
            throw std::runtime_error(message.toStdString());
    }
    void reject() override {
        cancelled=true;
        label.setText(cancelling);buttons.setEnabled(false);
    }
private:
    QString cancelling;
    std::atomic_bool cancelled{};
    QLabel label;
    QProgressBar progress;
    QDialogButtonBox buttons;
};

class NicknameEdit final : public QLineEdit {
public:
    using QLineEdit::QLineEdit;
protected:
    void keyPressEvent(QKeyEvent* event) override {
        QLineEdit::keyPressEvent(event);
        // Return submits the nickname. Keep the same press from launching the selected game.
        if(event->key()==Qt::Key_Return || event->key()==Qt::Key_Enter)event->accept();
    }
};

class Library final : public QWidget {
public:
    Library(const Options& opts,const Ini& ini)
        : options(opts), preferences(ini), library(ini), language(opts.language.value_or(ReadLanguage(ini))),
          renderer(language),
          big(opts.big_picture || ReadBigPicture(ini)),
          selected(InitialSelection(ini,opts.selection)), rows(LauncherCatalogue().size()) {
        setAcceptDrops(true);
        if(!opts.selection.empty() && library.Hidden(selected))library.show_hidden=true;
        library.Rebuild();
        RepairSelection();
        for(size_t i=0;i<rows.size();++i) {
            rows[i].inspection.game=LauncherCatalogue()[i].id;
            rows[i].inspection.state="checking";
        }
        const auto area=screen()->availableGeometry();
        const auto saved=ReadWindowSize(ini);
        desktop=saved?RestoreWindowSize(*saved,area.width(),area.height(),96)
                     :InitialCoverWindowSize(area.width(),area.height(),96,0,30,library.visible.size());
        setWindowTitle(Label(LauncherCaption()));
        setWindowIcon(QIcon(QCoreApplication::applicationDirPath()+"/share/evac-icon.png"));
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        resize(desktop.width,desktop.height);
        move(area.center()-rect().center());
        save.setAutoDefault(true);
        connect(&nickname,&QLineEdit::textChanged,this,[this]{save.setEnabled(nickname.text()!=savedName);});
        connect(&save,&QPushButton::clicked,this,[this]{Guard([this]{SaveNickname();});});
        connect(&nickname,&QLineEdit::returnPressed,this,[this]{
            if(save.isEnabled())save.click();
            if(!save.isEnabled())setFocus();
        });
        connect(&display,&QComboBox::activated,this,[this](int i){Guard([&]{
            const auto choice=choices.at(i);
            SaveSharedDisplay(options.root,Ini::ReadText(EnsureConfig(options.root)),choice);
            currentDisplay=choice;
            choices.front()={true,choice.width,choice.height};
            setFocus();
        });});
        connect(&scroll,&QScrollBar::valueChanged,this,[this](int value){layout.scroll=float(value);update();});
        connect(&inspections,&QFutureWatcher<Row>::finished,this,[this]{
            if(const auto index=scanQueue.Finish()) {
                Guard([&]{rows[*index]=inspections.result();});
                if(*index==selected)renderer.UpdateSideStatus(rows[*index].inspection);
                display.setEnabled(!rows[selected].provider);
                update();
            }
            StartNextInspection();
        });
        child.setStandardOutputFile(QProcess::nullDevice());
        connect(&child,&QProcess::readyReadStandardError,this,[this]{
            childErrors=(childErrors+child.readAllStandardError()).right(32*1024);
        });
        connect(&child,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
            if(error==QProcess::FailedToStart){activeCommand={};Return();LaunchFailed(child.errorString());}
        });
        stopTimeout.setSingleShot(true);
        connect(&stopTimeout,&QTimer::timeout,&child,&QProcess::kill);
        connect(&child,&QProcess::finished,this,[this](int code,QProcess::ExitStatus status){
            stopTimeout.stop();
            activeCommand={};
            const auto next=afterStop;
            afterStop=AfterStop::None;
            setEnabled(true);
            if(next==AfterStop::Close){close();return;}
            Return();
            if(next==AfterStop::Launch){Guard([this]{Launch();});return;}
            if(code || status==QProcess::CrashExit){
                auto reason=status==QProcess::CrashExit?child.errorString():tr("Game exited with code %1.").arg(code);
                // The ELF loader can exit before the game has opened a window or log.
                childErrors=(childErrors+child.readAllStandardError()).right(32*1024);
                static const QRegularExpression missingDependency(QStringLiteral(
                    R"(: (?:error while loading shared libraries: ([^:\r\n]+): cannot open shared object file|version [`']([^'\r\n]+)' not found))"));
                const auto missing=missingDependency.match(QString::fromLocal8Bit(childErrors));
                if(missing.hasMatch()) {
                    const auto name=missing.captured(missing.capturedStart(1)>=0?1:2);
                    reason=T(L"启动游戏缺少运行库：%1").arg(name);
                }
                LaunchFailed(reason);
            }
        });
        auto* toggle=new QShortcut(QKeySequence(Qt::Key_F11),this);
        toggle->setAutoRepeat(false);
        connect(toggle,&QShortcut::activated,this,[this]{if(!renderer.pageView)Guard([this]{SetBig(!big);});});
        auto* refresh=new QShortcut(QKeySequence(Qt::Key_F5),this);
        refresh->setAutoRepeat(false);
        connect(refresh,&QShortcut::activated,this,[this]{Guard([this]{
            if(renderer.pageView)return;
            const auto action=BigPictureKey(menu_keys,cave::key::F1+4);
            if(big && action!=MenuKey::None)Navigate(action);
            else ReloadPreferences();
        });});
        if(opts.preview.empty()) {
            try {
                controller=std::make_unique<MenuController>();
            } catch(const std::exception& ex) {qWarning("%s",ex.what());}
            connect(&poll,&QTimer::timeout,this,[this]{
                if(activeCommand.externalExit && child.state()==QProcess::Running)activeCommand.externalExit->Poll(child.processId(),controller.get());
                if(controller && isActiveWindow() && !QApplication::activeModalWidget() && !QApplication::activePopupWidget())
                    Guard([this]{Navigate(controller->Poll());});
            });
            // Background integrated games own their input. External exit shortcuts
            // still need polling even when the launcher has no focus.
            connect(&child,&QProcess::stateChanged,this,[this]{SyncInputTimer();});
            SyncInputTimer();
            if(update::Enabled(preferences))RefreshCatalogue(options.root);
            renderer.installVersion=[this](size_t index,const Provider& provider) {
                Guard([&]{ApplyVersion(index,{&provider,{},false,true});});
            };
            renderer.providers.Check(options.root,update::Enabled(preferences));
            connect(&providerTimer,&QTimer::timeout,this,[this] {
                auto& providers=renderer.providers;
                if(providers.Poll()){renderer.RefreshVersions();update();}
                if(!providers.install) {
                    if(providers.checks.empty())providerTimer.stop();
                    return;
                }
                if(auto result=providers.FinishInstall()) {
                    if(result->okay) {
                        RefreshCard(installCard);
                    } else if(!renderer.pageView && !renderer.sideView) {
                        providerError=QString::fromStdString(result->error).toStdWString();
                        QTimer::singleShot(15000,this,[this]{providerError.clear();update();});
                    }
                    renderer.RefreshVersions();
                    update();
                }
            });
            providerTimer.start(500);
            connect(&providerRefresh,&QTimer::timeout,this,[this]{
                if(renderer.providers.install)return;
                renderer.providers.Check(options.root,update::Enabled(preferences),false);
                providerTimer.start(500);
            });
            providerRefresh.start(6*60*60*1000);
            connect(qApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState state){
                SyncInputTimer();
                // Keep the library focused until the game actually takes over. A loader
                // failure can exit before mapping any window, even on the first event loop.
                if(state==Qt::ApplicationInactive && child.state()==QProcess::Running && !activeCommand.externalSdoj)
                    hide();
                if(state==Qt::ApplicationActive && isVisible() && child.state()==QProcess::NotRunning)
                    RefreshCard(selected);
            });
            Refresh();
            if(options.root==fs::canonical("/proc/self/exe").parent_path() && fs::is_regular_file(options.root/"release.json")) {
                updater=std::make_unique<update::LinuxUpdater>(this,options.root,language,[this]{
                    return !big && !renderer.providers.install && !scanQueue.Active() && child.state()==QProcess::NotRunning && nickname.text()==savedName;
                });
            }
        }
        ApplyPreferences();Reflow();RevealSelection();
    }
    void Open(){
        if(!isVisible() && !renderer.sideView)renderer.LoadLayout(options.root,this);
        if(big)showFullScreen();else show();
        if(!big && renderer.reopenSide && !renderer.sideView)ShowSide();
        setFocus();
    }
    void Preview() {
        const auto& path=options.preview;
        if(fs::exists(path))throw std::runtime_error("Preserve the existing launcher preview");
        rows=PreviewRows(options.root);
        const bool portrait=big && mode==BigPictureMode::Vertical;
        resize(portrait?720:1080,portrait?1280:900);
        layout={float(width()),float(height()),0,library.visible.size()};
        layout.scroll=std::clamp(layout.card(Position()).bottom-layout.footer(),0.f,layout.max_scroll());
        QImage image(size(),QImage::Format_RGB32);
        QPainter painter(&image);
        if(big)renderer.DrawBigPicture(painter,View(),rows,library,{},false,false,0,eandis);
        else renderer.Draw(painter,layout,rows,selected,-1,false,
            std::to_wstring(rows.size())+Translate(language,L" 部作品 · 按需安装游戏数据"),{},true,0,{},&library,false,nullptr,-1,eandis);
        painter.end();
        if(!path.parent_path().empty())fs::create_directories(path.parent_path());
        if(!image.save(QString::fromStdString(path.string()),"PNG"))throw std::runtime_error("Cannot save preview");
    }
private:
    const Options options;
    Ini preferences;
    GameLibrary library;
    Language language;
    LibraryRenderer renderer;
    std::unique_ptr<update::LinuxUpdater> updater;
    BigPictureMode mode;
    bool big{},menu{},eandis{},desktopMaximized{};
    size_t selected{},menuItem{};
    std::vector<Row> rows;
    Layout layout;
    WindowSize desktop{};
    NicknameEdit nickname{this};
    QPushButton save{this};
    QComboBox display{this};
    QScrollBar scroll{Qt::Vertical,this};
    DisplaySelection currentDisplay;
    std::vector<DisplaySelection> choices;
    QString savedName;
    std::array<Binding,16> menu_keys;
    std::unique_ptr<MenuController> controller;
    QTimer poll,providerTimer,providerRefresh;
    size_t installCard{};
    bool restoredBackup=false;
    std::wstring providerError;
    enum class AfterStop { None, Launch, Close };
    AfterStop afterStop=AfterStop::None;
    Command activeCommand;
    QTimer stopTimeout;
    QProcess child;
    QByteArray childErrors;
    std::string launchGame;
    std::wstring bigLaunchError;
    fs::file_time_type launchTime;
    QFutureWatcher<Row> inspections;
    InspectionQueue scanQueue{LauncherCatalogue().size()};
    std::shared_ptr<LibraryScan> scan;
    int hover=-1,buttonHover=-1,desktopFocus{};
    ExternalHit externalHover{},pressedExternal{};
    std::optional<size_t> press;
    std::optional<QPointF> origin;
    std::optional<CardDrag> drag;
    QString T(std::wstring_view text) const {return Label(Translate(language,text));}
    const Game& GameAtSelection() const {return LauncherCatalogue()[selected];}
    size_t Position() const {
        const auto i=std::ranges::find(library.visible,selected);
        return i==library.visible.end()?0:size_t(i-library.visible.begin());
    }
    BigPictureLayout View() const {return {float(width()),float(height()),library.visible.size(),Position(),mode};}
    void Guard(auto action) {
        try{action();}catch(const std::exception& ex){Inform(windowTitle(),QString::fromUtf8(ex.what()));}
    }
    bool SaveNickname() {
        if(nickname.text()==savedName)return true;
        const auto name=nickname.text().toStdString();
        const auto before=Ini::ReadText(EnsureConfig(options.root));
        const auto ini=Ini::Parse(before);
        const auto current=ResolveSharedSettings(ini);
        const DisplaySelection currentSize{current.fullscreen,current.window_width,current.window_height};
        (void)PreviewSharedPreferences(before,currentSize,name);
        if(current.nickname!=name) {
            const auto details=NicknameDisplayDetails(ini,name,options.root,language);
            if(!details.empty()) {
                Notice prompt(this,renderer.SettingsStyle(),T(L"确认排行榜昵称"),
                    T(L"部分游戏无法原样显示此昵称。完整昵称仍会保留。")+"\n\n"+Label(details));
                auto* cancel=prompt.add(T(L"返回修改"));
                auto* accept=prompt.add(T(L"仍然保存"),true);
                if(RunPrompt(prompt,cancel)!=accept) {
                    if(!big)nickname.setFocus();
                    return false;
                }
            }
            SaveSharedPreferences(options.root,before,currentSize,name);
        }
        savedName=nickname.text();
        save.setEnabled(false);
        return true;
    }
    void StartNextInspection() {
        if(child.state()!=QProcess::NotRunning)return;
        const auto index=scanQueue.Take(selected);
        if(!index)return;
        if(!scan)scan=std::make_shared<LibraryScan>(options.root);
        inspections.setFuture(QtConcurrent::run([batch=scan,index=*index]{return batch->Read(index);}));
    }
    void RefreshCard(size_t index) {
        scan.reset();
        scanQueue.RefreshOne(index);
        rows[index].inspection.state="checking";
        StartNextInspection();
        update();
    }
    void Refresh() {
        scan.reset();
        scanQueue.RefreshAll();
        StartNextInspection();
    }
    void ReloadPreferences() {
        if(child.state()!=QProcess::NotRunning)return;
        if(nickname.text()!=savedName &&
           !Ask(T(L"刷新配置"),T(L"刷新将放弃尚未保存的快捷设置，重新读取 config.ini。继续吗？")))return;
        preferences=Ini::Load(EnsureConfig(options.root));
        ApplyPreferences();
        if(updater)updater->Refresh();
        Refresh();
        update();
    }
    void ApplyPreferences() {
        const auto settings=ResolveSharedSettings(preferences);
        renderer.SetDesktopTheme(preferences);
        language=options.language.value_or(ReadLanguage(preferences));
        ApplyLauncherFont(language);
        mode=ReadBigPictureMode(preferences);
        eandis=ReadSdojRecomp(preferences);
        menu_keys=settings.keyboard;
        if(controller)controller->SetMappings(ControllerMappings(preferences));
        currentDisplay={settings.fullscreen,settings.window_width,settings.window_height};
        savedName=QString::fromStdString(settings.nickname);
        nickname.setText(savedName);
        save.setEnabled(false);
        StyleControls();
    }
    bool ArcadeSelected() const {return !library.visible.empty() && FindArcadeRecomp(GameAtSelection().id);}
    void PopulateDisplay() {
        const bool arcade=ArcadeSelected();
        choices=GameDisplayChoices(currentDisplay,arcade);
        display.clear();
        for(const auto choice:choices) {
            if(choice.fullscreen)display.addItem(T(L"全屏"));
            else if(arcade)display.addItem(T(L"窗口模式"));
            else display.addItem(QString("%1 × %2").arg(choice.width).arg(choice.height));
        }
        display.setCurrentIndex(int(std::ranges::find(choices,currentDisplay)-choices.begin()));
    }
    void StyleControls() {
        setProperty("dialogStyle",renderer.SettingsStyle());
        auto font=LauncherFont(language);
        font.setPixelSize(13);
        nickname.setFont(font);save.setFont(font);display.setFont(font);
        const auto& colors=renderer.Colors();
        const auto hex=[](QRgb color){return QColor::fromRgb(color).name();};
        const auto style=QStringLiteral(
            "QLineEdit{background:%1;color:%2;border:1px solid %3;padding:0 6px;}"
            "QPushButton{border:1px solid %3;background:%1;color:%4;}"
            "QPushButton:hover:enabled,QComboBox:hover:enabled{border-color:%8;}"
            "QPushButton:disabled{color:%5;background:%6;}"
            "QComboBox{background:%1;color:%2;border:1px solid %3;padding-left:7px;}"
            "QComboBox QAbstractItemView{background:%1;color:%2;selection-background-color:%9;selection-color:%10;}"
            "QLineEdit:focus,QPushButton:focus,QComboBox:focus{border:1px solid %7;}");
        // Keep this palette local to the desktop controls. Dialogs have their own system style.
        const auto sheet=style.arg(hex(colors.card),hex(colors.text),hex(colors.border),hex(colors.secondary),
                                   hex(colors.disabled_text),hex(colors.disabled),hex(colors.selection),
                                   hex(colors.hover_border),hex(colors.action)).arg(hex(colors.action_text));
        nickname.setStyleSheet(sheet);save.setStyleSheet(sheet);display.setStyleSheet(sheet);
        scroll.setStyleSheet(ScrollBarStyle(colors));
        save.setText(T(L"保存"));
        PopulateDisplay();
    }
    void Reflow() {
        layout={float(width()),float(height()),float(scroll.value()),library.visible.size()};
        const bool needsScroll=!big && !renderer.pageView && layout.max_scroll()>0;
        const auto extent=scroll.sizeHint().width();
        if(needsScroll)layout.width-=extent;
        scroll.setRange(0,qCeil(layout.max_scroll()));
        scroll.setPageStep(qFloor(layout.viewport_height()));
        scroll.setGeometry(width()-extent,0,extent,height());
        scroll.setVisible(needsScroll);
        const auto place=[this](QWidget& widget,ViewRect r){
            widget.setGeometry(qRound(r.left),qRound(r.top),qRound(r.right-r.left),qRound(r.bottom-r.top));
            widget.setVisible(!big && !renderer.pageView);
        };
        place(nickname,layout.nickname());place(save,layout.save());display.hide();
        update();
    }
    void RepairSelection() {
        if(!library.visible.empty() && std::ranges::find(library.visible,selected)==library.visible.end()) {
            selected=library.visible.front();
            if(renderer.sideView)ShowSide();
        }
        if(!choices.empty() && (choices.size()==2)!=ArcadeSelected())PopulateDisplay();
        display.setEnabled(!rows[selected].provider);
    }
    void RevealSelection() {
        if(big || library.visible.empty())return;
        const auto r=layout.card(Position());
        if(r.top<layout.header())scroll.setValue(qFloor(layout.scroll+r.top-layout.header()));
        else if(r.bottom>layout.footer())scroll.setValue(qCeil(layout.scroll+r.bottom-layout.footer()));
    }
    void Select(size_t index){
        const bool wasArcade=ArcadeSelected();
        desktopFocus=0;
        const bool changed=index!=selected;
        if(changed)bigLaunchError.clear();
        selected=index;
        if(changed && renderer.sideView)ShowSide();
        display.setEnabled(!rows[selected].provider);
        if(wasArcade!=ArcadeSelected())PopulateDisplay();
        RevealSelection();setFocus();update();
    }
    void Write(std::string key,std::string value) {
        const IniEdit edit{"collection",std::move(key),std::move(value)};
        UpdateConfig(options.root,Ini::ReadText(EnsureConfig(options.root)),{&edit,1});
    }
    WindowSize DesktopSize() const {
        if(big)return desktop;
        const auto bounds=(isMaximized() || isMinimized())?normalGeometry():geometry();
        return bounds.isValid()?WindowSize{bounds.width(),bounds.height()}:desktop;
    }
    void SetBig(bool next) {
        CancelPress();
        desktopFocus=0;
        if(!big){desktop=DesktopSize();desktopMaximized=isMaximized();}
        if(next){renderer.SaveLayout(options.root,{},isMaximized(),this);renderer.CloseSide();}
        big=next;menu=false;SaveSelection(options.root,selected,desktop,big);
        if(big)showFullScreen();
        else if(desktopMaximized)showMaximized();
        else {showNormal();resize(desktop.width,desktop.height);}
        if(!next && renderer.reopenSide)ShowSide();
        if(controller)controller->Reset();
        Reflow();RevealSelection();setFocus();
    }
    void Return(){
        if(big)showFullScreen();else show();
        setFocus();raise();activateWindow();
        if(controller)controller->Reset();
        RefreshCard(selected);
    }
    void LaunchFailed(const QString& reason) {
        const auto& id=launchGame;
        try {
            // A native runtime may already have written the full session. Prefer it to
            // a second report containing only the launcher's exit status.
            const auto sessions=reports::RecentSessions(options.root);
            if (!std::ranges::any_of(sessions,[&](const auto& s){return s.game==id && s.modified>=launchTime;})) {
                const auto details=reason.toStdString()+"\n"+childErrors.toStdString();
                reports::RecordLaunchFailure(options.root,id,details);
            }
        } catch (const std::exception& e) { std::fprintf(stderr,"Cannot record launch failure: %s\n",e.what()); }
        if(big) {
            bigLaunchError=reason.simplified().toStdWString();
            update();
            return;
        }
        Guard([&]{OpenSettings(reason);});
    }
    QWidget* DialogOwner() {return renderer.pageView?static_cast<QWidget*>(renderer.pageView):this;}
    QStringList Pick(FilePicker::Mode mode,QString title,QString initial,QStringList filters={}) {
        FilePicker picker(DialogOwner(),language,renderer.SettingsStyle(),title,mode,initial,filters);
        picker.setFont(LauncherFont(language));
        return picker.exec()==QDialog::Accepted?picker.selectedFiles():QStringList{};
    }
    bool Ask(QString title,QString body) {
        Notice panel(DialogOwner(),renderer.SettingsStyle(),title,body);
        auto* cancel=panel.add(T(L"取消"));
        auto* accept=panel.add(DialogText(language,"确定","OK","決定"),true);
        return RunPrompt(panel,cancel)==accept;
    }
    void Inform(QString title,QString body) {
        Notice panel(DialogOwner(),renderer.SettingsStyle(),title,body);
        RunPrompt(panel,panel.add(T(L"关闭")));
    }
    QAbstractButton* RunPrompt(Notice& prompt,QAbstractButton* cancel) {
        prompt.setFont(LauncherFont(language));
        // The normal library poll pauses while a modal dialog owns the input.
        QTimer input;
        if(controller) {
            controller->Reset();
            connect(&input,&QTimer::timeout,&prompt,[&]{
                if(!prompt.isActiveWindow())return;
                const auto key=controller->Poll();
                auto* focus=prompt.focusWidget();
                if(key==MenuKey::Left || key==MenuKey::Right) {
                    QKeyEvent tab(QEvent::KeyPress,key==MenuKey::Left?Qt::Key_Backtab:Qt::Key_Tab,Qt::NoModifier);
                    QApplication::sendEvent(focus?focus:&prompt,&tab);
                } else if(key==MenuKey::Back)cancel->click();
                else if(key==MenuKey::Confirm) {
                    if(auto* button=qobject_cast<QAbstractButton*>(focus))button->click();
                }
            });
            input.start(16);
        }
        prompt.exec();
        if(controller)controller->Reset();
        return prompt.clickedButton();
    }
    void StopExternalFor(AfterStop next) {
        if(afterStop!=AfterStop::None)return;
        Notice prompt(this,renderer.SettingsStyle(),QStringLiteral("SDOJ-Recomp"),
            T(L"SDOJ-Recomp 仍在运行。结束进程并继续？尚未保存的进度可能会丢失。"));
        auto* cancel=prompt.add(T(L"取消"));
        auto* stop=prompt.add(DialogText(language,"结束进程","End process","プロセスを終了"),true);
        connect(&child,&QProcess::finished,&prompt,&QDialog::reject);
        const bool accepted=RunPrompt(prompt,cancel)==stop;
        if(child.state()==QProcess::NotRunning) {
            if(next==AfterStop::Close)QTimer::singleShot(0,this,&QWidget::close);
            else Launch();
        } else if(accepted) {
            afterStop=next;
            setEnabled(false);
            stopTimeout.start(3000);
            child.terminate();
        }
    }
    void ChooseArcadeRom(const ArcadeRecomp& arcade,const fs::path& current) {
        const auto initial=fs::is_regular_file(current)?current.parent_path():current;
        const auto file=Pick(FilePicker::File,T(L"选择 ROM…"),QString::fromStdString(initial.string()),{"*.zip","*.ZIP"}).value(0);
        if(file.isEmpty())return;
        const fs::path path=file.toStdString();
        if(!IsArcadeRomFile(arcade.game.id,path))throw std::runtime_error(T(arcade.rom_hint).toStdString());
        if(!SaveNickname())return;
        SetDataDirectory(options.root,arcade.game,path);
        RefreshCard(selected);
    }
    void ShowNativeSetup(const Provider& provider,const std::string& reason) {
        Notice box(DialogOwner(),renderer.SettingsStyle(),QString::fromStdString(provider.repository),
            QString::fromStdString(reason)+"\n\n"+T(L"请完整解压到以下目录，第三方版本使用独立存档。")+"\n"+
            QString::fromStdString((options.root/provider.directory).string())+"\n"+
            QString::fromStdString(provider.builds.at(kProviderTarget)+" · "+provider.data+"/"));
        auto* release=box.add(T(L"打开官方发布页"),true);
        auto* close=box.add(T(L"关闭"));
        if(RunPrompt(box,close)==release)QDesktopServices::openUrl(QUrl(Label(provider.project)+"/releases/latest"));
    }
    void ShowRecompSetup(const ArcadeRecomp* arcade=nullptr) {
        const bool install=!arcade || rows[selected].inspection.state=="arcade_program_missing";
        QStringList text;
        if(install) {
            const auto directory=arcade?DataChild(options.root,arcade->game.executable).parent_path():
                options.root/kSdojRecompDirectory;
            text<<T(L"将 Linux x64 发布包解压到此目录，只保留一个版本。")<<QString::fromStdString(directory.string());
        }
        fs::path data;
        if(arcade) {
            data=rows[selected].inspection.data_dir;
            if(install)text<<QString{};
            text<<T(arcade->rom_hint)<<QString::fromStdString(data.string());
        }
        Notice box(this,renderer.SettingsStyle(),T(arcade?arcade->setup_title:L"安装 SDOJ-Recomp"),text.join('\n'));
        auto* choose=arcade?box.add(T(L"选择 ROM…"),true):nullptr;
        auto* releases=install?box.add(T(L"打开官方发布页"),true):nullptr;
        auto* close=box.add(T(L"关闭"));
        const auto clicked=RunPrompt(box,close);
        if(choose && clicked==choose)ChooseArcadeRom(*arcade,data);
        if(releases && clicked==releases)QDesktopServices::openUrl(QUrl(
            arcade?Label(arcade->project)+"/releases/latest":Label(kSdojRecompRelease)));
    }
    void Launch(){
        if(library.visible.empty() || (renderer.providers.install && selected==installCard))return;
        if(child.state()!=QProcess::NotRunning) {
            if(activeCommand.externalSdoj)StopExternalFor(AfterStop::Launch);
            return;
        }
        const auto& game=GameAtSelection();
        if(rows[selected].inspection.state=="not_built")return;
        if(rows[selected].inspection.state=="provider_setup") {
            ShowNativeSetup(*rows[selected].provider,rows[selected].inspection.reason);
            return;
        }
        if(const auto* arcade=FindArcadeRecomp(game.id)) {
            const auto data=Ini::Load(ConfigPath(options.root)).DataDirectory(game);
            rows[selected].inspection=InspectArcadeRecomp(*arcade,options.root,data);
            update();
            if(ArcadeNeedsSetup(rows[selected].inspection)){ShowRecompSetup(arcade);return;}
        } else if(game.id=="sdoj" && eandis && !fs::is_regular_file(SdojRecompExecutable(options.root))) {
            ShowRecompSetup();return;
        }
        launchGame=game.id;
        bigLaunchError.clear();
        childErrors.clear();
        launchTime=fs::file_time_type::clock::now();
        if(!CanPlay(rows[selected].inspection) && !(game.id=="sdoj" && eandis)) {
            if (rows[selected].inspection.state=="missing_runtime") LaunchFailed(
                QString::fromStdString(rows[selected].inspection.missing_runtime.front())+": "+T(L"运行组件不可用"));
            return;
        }
        if(!SaveNickname())return;
        SaveSelection(options.root,selected,DesktopSize(),big);
        try { activeCommand=LaunchCommand(options.root,game,options.profile,{},qRound(96*devicePixelRatioF())); }
        catch (const std::exception& e) { LaunchFailed(QString::fromUtf8(e.what())); return; }
        StartProcess(child,activeCommand);
    }
    void Navigate(MenuKey key) {
        if(key==MenuKey::None)return;
        if(renderer.pageView){renderer.PageInput(key);return;}
        if(big && menu) {
            if(key==MenuKey::Up || key==MenuKey::Left)menuItem=0;
            if(key==MenuKey::Down || key==MenuKey::Right)menuItem=1;
            if(key==MenuKey::Back)menu=false;
            if(key==MenuKey::Confirm){if(menuItem)close();else SetBig(false);}
            update();return;
        }
        if(big && key==MenuKey::Back){menu=true;menuItem=0;update();return;}
        if(library.visible.empty())return;
        if(key==MenuKey::Details){if(big)GameMenu(selected,{},ExternalControl::Details);return;}
        if(key==MenuKey::Confirm){Launch();return;}
        const auto current=Position();
        const auto next=big?View().Move(key):MoveDesktopCard(layout,current,key);
        if(next!=current)Select(library.visible[next]);
    }
    void ImportPackages(const Game& game,const QString& initial) {
        const auto files=Pick(FilePicker::Multiple,T(L"选择游戏本体 PKG，可同时选择更新包"),initial,{"*.pkg","*.PKG"});
        if(files.isEmpty())return;
        if(files.size()>2)throw std::runtime_error(T(L"请选择一个本体包，最多附带一个更新包。").toStdString());

        QDialog confirm(DialogOwner(),Qt::Dialog|Qt::FramelessWindowHint);
        confirm.setObjectName("preferences");
        confirm.setStyleSheet(renderer.SettingsStyle());
        confirm.setFont(LauncherFont(language));
        confirm.setWindowTitle(T(L"导入 PS4 PKG…"));
        QVBoxLayout form(&confirm);
        auto* heading=new QLabel(confirm.windowTitle());
        heading->setObjectName("title");
        form.addWidget(heading);
        form.addWidget(new QLabel(T(L"每个包的密码可留空，默认使用 32 个零。")));
        std::vector<QLineEdit*> fields;
        for(const auto& file:files) {
            auto* label=new QLabel(QFileInfo(file).fileName());
            label->setTextFormat(Qt::PlainText);
            form.addWidget(label);
            auto* key=new QLineEdit;
            key->setEchoMode(QLineEdit::Password);
            key->setMaxLength(32);
            form.addWidget(key);
            fields.push_back(key);
        }
        auto* target=new QLabel(T(L"导入到：")+QString::fromStdString(DataChild(options.root,game.data_dir).string()));
        target->setTextFormat(Qt::PlainText);
        form.addWidget(target);
        QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
        buttons.button(QDialogButtonBox::Ok)->setText(DialogText(language,"导入","Import","インポート"));
        buttons.button(QDialogButtonBox::Ok)->setObjectName("primary");
        buttons.button(QDialogButtonBox::Cancel)->setText(T(L"取消"));
        form.addWidget(&buttons);
        connect(&buttons,&QDialogButtonBox::rejected,&confirm,&QDialog::reject);
        connect(&buttons,&QDialogButtonBox::accepted,&confirm,[&] {
            for(auto* field:fields) {
                if(!field->text().isEmpty() && field->text().toUtf8().size()!=32) {
                    Notice error(&confirm,renderer.SettingsStyle(),confirm.windowTitle(),T(L"PKG 密码须为 32 字节。"));
                    RunPrompt(error,error.add(T(L"关闭")));
                    field->setFocus();
                    return;
                }
            }
            confirm.accept();
        });
        if(confirm.exec()!=QDialog::Accepted || !SaveNickname())return;
        std::vector<Ps4PkgInput> inputs;
        for(size_t i=0;i<fields.size();++i)
            inputs.push_back({files[qsizetype(i)].toStdString(),fields[i]->text().toStdString()});
        CopyDialog(DialogOwner(),language).Run([&](const CopyProgress& report,const std::atomic_bool& cancelled) {
            ImportPs4Game(options.root,game,inputs,report,cancelled);
        });
        RefreshCard(selected);
    }

    void Data(QWidget* anchor) {
        if(library.visible.empty())return;
        const auto& game=GameAtSelection();
        if(rows[selected].provider && !rows[selected].provider->acceptsDataRoot) {
            ShowNativeSetup(*rows[selected].provider,rows[selected].inspection.reason);
            return;
        }
        const auto folder=Resolve(options.root,Ini::Load(EnsureConfig(options.root)).DataDirectory(game));
        QMenu chooser(anchor);
        chooser.setStyleSheet(renderer.SettingsStyle());
        auto* directory=chooser.addAction(T(L"选择数据目录…"));
        QAction* file=nullptr;
        if(game.backend=="ps2" || game.backend=="arcade")
            file=chooser.addAction(T(game.backend=="ps2"?L"选择光盘镜像…":L"选择 ROM…"));
        QAction* container=nullptr;
        if(game.backend=="xbox360")
            container=chooser.addAction(T(game.id=="guwange"?L"导入 XBLA 内容包…":L"导入 Xbox 360 光盘镜像…"));
        QAction* pkg=nullptr;
        if(game.backend=="ps4" && rows[selected].inspection.state!="not_built")pkg=chooser.addAction(T(L"导入 PS4 PKG…"));
        QAction* copy=nullptr;
        if(game.integrated && !FindArcadeRecomp(game.id))copy=chooser.addAction(T(L"复制到合集…"));
        QAction* save=nullptr;
        if(game.backend=="ps2") {
            chooser.addSeparator();
            save=chooser.addAction(T(L"导入记忆卡存档…"));
        }
        const auto* choice=chooser.exec(anchor->mapToGlobal(QPoint(0,anchor->height())));
        if(!choice)return;
        const auto initial=QString::fromStdString((fs::is_regular_file(folder)?folder.parent_path():folder).string());
        if(choice==pkg){ImportPackages(game,initial);return;}
        if(choice==save) {
            const auto fileName=Pick(FilePicker::File,save->text(),initial,{"*.psu","*.PSU"}).value(0);
            if(fileName.isEmpty() || !Ask(save->text(),
                T(L"导入到当前玩家的记忆卡？同名存档会先备份。")))return;
            const auto backup=ImportPs2Save(Paths(options.root,game.id,folder,options.profile),game.id,fileName.toStdString());
            auto message=T(L"已导入记忆卡存档。");
            if(!backup.empty())message+="\n\n"+T(L"旧档备份")+"\n"+QString::fromStdString(backup.string());
            Inform(save->text(),message);
            return;
        }
        QString path;
        if(choice==directory || choice==copy)path=Pick(FilePicker::Folder,
            choice==copy?T(L"选择要复制到合集的游戏原始数据目录"):directory->text(),initial).value(0);
        else if(choice==file) {
            if(const auto* arcade=FindArcadeRecomp(game.id)){ChooseArcadeRom(*arcade,folder);return;}
            path=Pick(FilePicker::File,file->text(),initial,{"*.iso","*.chd","*.ISO","*.CHD"}).value(0);
        }
        else if(choice==container)path=Pick(FilePicker::File,container->text(),initial,
                         game.id=="guwange"?QStringList{}:QStringList{"*.iso","*.ISO"}).value(0);
        if(path.isEmpty())return;
        auto data=fs::path(path.toStdString());
        if(choice==copy || choice==container) {
            const auto target=DataChild(options.root,game.data_dir);
            const auto prompt=T(L"将完整复制并校验游戏数据。\n\n来源：")+path+T(L"\n目标：")+QString::fromStdString(target.string())+
                T(PreservesXArrangeOnImport(game.id)?L"\n\n导入会保留目标中的放置说明和 X Arrange 曲包。\n继续吗？":
                    L"\n\n源文件保持不变。目标须为空或只含放置说明；已有游戏数据不会被覆盖。\n继续吗？");
            if(!Ask(T(L"复制到合集"),prompt) || !SaveNickname())return;
            CopyDialog(DialogOwner(),language).Run([&](const CopyProgress& report,const std::atomic_bool& cancelled) {
                if(choice==container)ImportXboxGame(options.root,game,data,report,cancelled);
                else CopyDataToCollection(options.root,game,data,report,[&]{return cancelled.load();});
            });
        } else {
            if(!SaveNickname())return;
            SetDataDirectory(options.root,game,data);
        }
        RefreshCard(selected);
    }


    std::optional<size_t> At(const QPointF& point) const {
        if(big) {
            if(menu)return {};
            const auto v=View();
            for(auto i=v.First();i<v.Last();++i)if(Inside(v.Card(i),point.x(),point.y()))return library.visible[i];
        } else if(point.y()>=layout.header() && point.y()<layout.footer()){
            for(size_t i=0;i<library.visible.size();++i)
                if(Inside(layout.card(i),point.x(),point.y()))return library.visible[i];
        }
        return {};
    }
    ExternalHit LinkAt(const QPointF& p) const {
        if(big || library.visible.empty())return {};
        const auto selectedUrl=CardProject(GameAtSelection(),rows[selected],eandis);
        if(!selectedUrl.empty() && Inside(layout.project_link(selectedUrl),p.x(),p.y()))
            return {ExternalControl::ProjectLink,selectedUrl};
        if(const auto game=At(p)) {
            const auto pos=std::ranges::find(library.visible,*game)-library.visible.begin();
            return CardControlAt(*game,rows[*game],eandis,layout.card(pos),p.x(),p.y());
        }
        return {};
    }
    void SyncInputTimer() {
        const bool active=QGuiApplication::applicationState()==Qt::ApplicationActive;
        const bool shortcut=activeCommand.externalExit && child.state()==QProcess::Running;
        if(shortcut || (active && controller && !renderer.pageView)) {
            if(!poll.isActive())poll.start(16);
        } else poll.stop();
    }
    void OpenSettings(QString failure={}) {
        if(renderer.pageView || child.state()!=QProcess::NotRunning)return;
        poll.stop();
        nickname.hide();save.hide();display.hide();scroll.hide();
        const auto restore=qScopeGuard([&]{
            if(controller)controller->Reset();
            SyncInputTimer();
            Reflow();update();
        });
        const auto result=renderer.SettingsPage(this,0,options.root,selected,rows[selected].provider ||
            ArcadeSelected() || (GameAtSelection().id=="sdoj" && eandis),
            [this](QWidget* anchor){Data(anchor);},failure);
        using Result=LibraryRenderer::SettingsResult;
        if(result==Result::Restored)restoredBackup=true;
        if(result==Result::DataSaved)Refresh();
        if(result==Result::Saved || result==Result::DataSaved || result==Result::Restored) {
            preferences=Ini::Load(EnsureConfig(options.root));
            const auto shared=ResolveSharedSettings(preferences);
            currentDisplay={shared.fullscreen,shared.window_width,shared.window_height};
            PopulateDisplay();
            menu_keys=shared.keyboard;
            if(controller)controller->SetMappings(ControllerMappings(preferences));
        }
    }
    void Click(const QPointF& p) {
        desktopFocus=0;
        setFocus();
        update();
        const auto hit=[&](ViewRect r){return Inside(r,p.x(),p.y());};
        if(big){
            const auto v=View();
            if(menu){
                for(size_t i=0;i<2;++i)if(hit(v.MenuItem(i))){menuItem=i;Navigate(MenuKey::Confirm);return;}
                return;
            }
            if(hit(v.DesktopButton())){SetBig(false);return;}
            if(const auto game=At(p);game && *game==selected){Launch();return;}
        } else {
            if(updater && updater->Visible() && hit(layout.update_badge())){updater->Show();return;}
            if(hit(layout.big_picture_button())){SetBig(true);return;}
            const auto link=LinkAt(p);
            if(link.OpensDetails()){
                if(child.state()==QProcess::NotRunning)GameMenu(link.game,mapToGlobal(p.toPoint()),link.control);
                return;
            }
            if(!link.url.empty()){QDesktopServices::openUrl(QUrl(Label(link.url)));return;}
            if(hit(layout.hidden_games())){library.show_hidden=!library.show_hidden;library.Rebuild();RepairSelection();Reflow();return;}
            if(hit(layout.theme_button())){ToggleTheme();return;}
            if(hit(layout.side_button())){ToggleSide();return;}
            if(hit(layout.language_button())){
                const auto r=layout.language_button();
                const auto i=renderer.LanguageMenu(mapToGlobal(QPoint(qRound(r.right),qRound(r.bottom))));
                if(i>=0) {
                    language=std::array{Language::Chinese,Language::English,Language::Japanese}[i];
                    ApplyLauncherFont(language);
                    Write("language",LanguageCode(language));StyleControls();update();
                    if(renderer.sideView)ShowSide();
                }
                return;
            }
            if(hit(layout.play())){Launch();return;}
            if(hit(layout.settings_button())){OpenSettings();return;}
        }
        if(const auto i=At(p))Select(*i);
    }
    void ToggleTheme() {
        Write("theme",renderer.IsDark()?"light":"dark");
        preferences=Ini::Load(EnsureConfig(options.root));
        renderer.SetDesktopTheme(preferences);
        StyleControls();Reflow();
        if(renderer.sideView)ShowSide();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter canvas(this);
        if(big)renderer.DrawBigPicture(canvas,View(),rows,library,
            GameAtSelection().id==launchGame?std::wstring_view(bigLaunchError):std::wstring_view{},
            false,menu,menuItem,eandis);
        else {
            std::wstring_view hint;
            if(!library.visible.empty()) {
                const auto& game=GameAtSelection();
                hint=GameSettingsHint(game,preferences);
                if(rows[selected].provider)hint=L"请在游戏内设置按键";
            }
            const std::wstring_view translated=hint.empty()?L"":Translate(language,hint);
            renderer.Draw(canvas,layout,rows,selected,hover,false,selected==installCard?providerError:std::wstring{}, {},false,hasFocus()?desktopFocus:0,translated,&library,updater && updater->Visible(),
                          drag?&*drag:nullptr,buttonHover,eandis,externalHover);
        }
    }
    void dragEnterEvent(QDragEnterEvent* event) override {
        const auto urls=event->mimeData()->urls();
        if(urls.size()==1 && urls.front().isLocalFile())event->acceptProposedAction();
    }
    void dropEvent(QDropEvent* event) override {
        const auto urls=event->mimeData()->urls();
        if(urls.size()!=1 || !urls.front().isLocalFile() || child.state()!=QProcess::NotRunning || renderer.pageView)return;
        Guard([&]{
            if(auto index=renderer.DropPackage(this,options.root,FromUtf8(urls.front().toLocalFile().toStdString()))) {
                installCard=*index;
                providerTimer.start(500);
                event->acceptProposedAction();
                update();
            }
        });
    }
    void moveEvent(QMoveEvent*) override {renderer.AlignSide();}
    void resizeEvent(QResizeEvent*) override {renderer.AlignSide();Reflow();if(renderer.pageView)renderer.pageView->setGeometry(rect());}
    bool DesktopActionEnabled(int slot) const {
        const bool hasGame=!library.visible.empty();
        switch(slot) {
        case 15:return updater && updater->Visible();
        case kProjectLinkFocus:return hasGame && !CardProject(GameAtSelection(),rows[selected],eandis).empty();
        default:return FooterActions(hasGame?&GameAtSelection():nullptr,rows[selected].inspection,eandis,false,
                                     {!rows[selected].provider,true}).AllowsFocus(slot);
        }
    }
    bool focusNextPrevChild(bool next) override {
        if(renderer.pageView){renderer.PageInput(MenuKey::Details);return true;}
        if(big || origin)return true;
        int slot=desktopFocus;
        if(display.hasFocus())slot=1;
        else if(nickname.hasFocus())slot=2;
        else if(save.hasFocus())slot=3;
        constexpr int count=kThemeFocus+1;
        do {
            slot=(slot+(next?1:count-1))%count;
            QWidget* target=this;
            if(slot==1)target=&display;
            if(slot==2)target=&nickname;
            if(slot==3)target=&save;
            if(target->isEnabled() && DesktopActionEnabled(slot)) {
                desktopFocus=target==this?slot:0;
                target->setFocus(next?Qt::TabFocusReason:Qt::BacktabFocusReason);
                update();
                break;
            }
        } while(slot!=0);
        return true;
    }
    void closeEvent(QCloseEvent* e) override {
        if(renderer.pageView)renderer.PageInput(MenuKey::Back);
        if(renderer.providers.install){e->ignore();Inform(T(L"运行版本"),T(L"正在安装…"));return;}
        if(activeCommand.externalSdoj && child.state()!=QProcess::NotRunning) {
            e->ignore();
            StopExternalFor(AfterStop::Close);
            return;
        }
        if(!big && !restoredBackup)renderer.SaveLayout(options.root,{},isMaximized(),this);
        renderer.CloseSide();
        if(!restoredBackup)Guard([this]{SaveSelection(options.root,selected,DesktopSize(),big);});
        e->accept();
    }
    void keyPressEvent(QKeyEvent* e) override {
        if(renderer.pageView){e->accept();return;}
        if(origin) {
            if(e->key()==Qt::Key_Escape){CancelPress();update();}
            return;
        }
        if(big) {
            const auto action=BigPictureKey(menu_keys,QtBindingKey(*e));
            if(action!=MenuKey::None) {
                if(!e->isAutoRepeat() || (action!=MenuKey::Confirm && action!=MenuKey::Back && action!=MenuKey::Details))
                    Guard([&]{Navigate(action);});
                return;
            }
            if(!library.visible.empty() && (e->key()==Qt::Key_Home || e->key()==Qt::Key_End)) {
                Select(e->key()==Qt::Key_Home?library.visible.front():library.visible.back());
                return;
            }
            QWidget::keyPressEvent(e);
            return;
        }
        if(desktopFocus && (e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter || e->key()==Qt::Key_Space)) {
            if(!e->isAutoRepeat() && DesktopActionEnabled(desktopFocus))Guard([this]{
                if(desktopFocus==kThemeFocus){ToggleTheme();return;}
                auto button=layout.focus_button(desktopFocus);
                if(desktopFocus==kProjectLinkFocus)button=layout.project_link(CardProject(GameAtSelection(),rows[selected],eandis));
                Click({(button.left+button.right)/2,(button.top+button.bottom)/2});
            });
            return;
        }
        MenuKey key;
        if(e->key()==Qt::Key_Menu || (e->key()==Qt::Key_F10 && e->modifiers()==Qt::ShiftModifier)) {
            if(!library.visible.empty()) {
                const auto card=layout.card(Position());
                GameMenu(selected,mapToGlobal(QPoint(qRound(card.left),qRound(card.top))));
            }
            return;
        }
        switch(e->key()) {
        case Qt::Key_Home:case Qt::Key_End:
            if(!library.visible.empty())Select(e->key()==Qt::Key_Home?library.visible.front():library.visible.back());
            return;
        case Qt::Key_PageUp:case Qt::Key_PageDown:
            scroll.setValue(scroll.value()+(e->key()==Qt::Key_PageUp?-1:1)*scroll.pageStep());
            return;
        case Qt::Key_Up:key=MenuKey::Up;break; case Qt::Key_Down:key=MenuKey::Down;break;
        case Qt::Key_Left:key=MenuKey::Left;break; case Qt::Key_Right:key=MenuKey::Right;break;
        case Qt::Key_Return:case Qt::Key_Enter:case Qt::Key_Space:key=MenuKey::Confirm;break;
        case Qt::Key_Escape:key=MenuKey::Back;break;
        default:QWidget::keyPressEvent(e);return;
        }
        Guard([&]{Navigate(key);});
    }
    void wheelEvent(QWheelEvent* e) override {
        const auto pixels=e->pixelDelta().y(),angle=e->angleDelta().y();
        const auto delta=pixels?pixels:angle;
        if(big && delta) {
            const bool down=delta<0;
            const auto key=menu || View().Portrait()?(down?MenuKey::Down:MenuKey::Up):(down?MenuKey::Right:MenuKey::Left);
            Guard([&]{Navigate(key);});
        } else if(!big)scroll.setValue(scroll.value()-(pixels?pixels:qRound(angle*.75)));
        e->accept();
    }
    void CancelPress() {
        origin.reset();press.reset();drag.reset();pressedExternal={};
    }
    void mousePressEvent(QMouseEvent* e) override {
        if(e->button()!=Qt::LeftButton)return;
        origin=e->position();
        pressedExternal=LinkAt(*origin);
        press=pressedExternal.control==ExternalControl::None?At(*origin):std::nullopt;
        drag.reset();
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override {
        if(e->button()!=Qt::LeftButton)return;
        mousePressEvent(e);
        if(!big && press) {
            const auto game=*press;
            CancelPress();
            Guard([&]{Select(game);Launch();});
        }
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        const auto p=e->position();
        const auto next=At(p);
        hover=next?int(*next):-1;
        buttonHover=Inside(layout.theme_button(),p.x(),p.y())?kThemeFocus:layout.footer_button_at(p.x(),p.y());
        auto link=LinkAt(p);
        if(link.OpensDetails() && child.state()!=QProcess::NotRunning)link={};
        if(link!=externalHover) {
            externalHover=link;
            if(link.control==ExternalControl::None)unsetCursor();
            else setCursor(Qt::PointingHandCursor);
        }
        if(!big && press && (e->buttons()&Qt::LeftButton) && (p-*origin).manhattanLength()>=QApplication::startDragDistance()){
            const auto i=std::ranges::find(library.visible,*press)-library.visible.begin();
            const auto r=layout.card(i);
            const auto dx=float(p.x()-origin->x()),dy=float(p.y()-origin->y());
            drag=CardDrag{*press,{r.left+dx,r.top+dy,r.right+dx,r.bottom+dy},{}};
            if(const auto j=layout.drop_position(p.x(),p.y());j && library.visible.at(*j)!=*press){
                const auto dest=layout.card(*j);
                const auto edge=*j>size_t(i)?dest.right+6:dest.left-6;
                drag->insertion=ViewRect{edge-2,dest.top+8,edge+2,dest.bottom-8};
            }
        }
        update();
    }
    void leaveEvent(QEvent*) override {hover=-1;buttonHover=-1;externalHover={};unsetCursor();update();}
    void mouseReleaseEvent(QMouseEvent* e) override {
        if(e->button()!=Qt::LeftButton || !origin)return;
        const auto p=e->position();
        const bool click=!drag && pressedExternal==LinkAt(p) &&
            (pressedExternal.control!=ExternalControl::None || press==At(p)) &&
            (*origin-p).manhattanLength()<QApplication::startDragDistance();
        const auto dragged=drag;
        CancelPress();
        Guard([&]{
            if(dragged){
                const auto to=layout.drop_position(p.x(),p.y());
                if(to && library.visible.at(*to)!=dragged->game){
                    auto reordered=library;
                    reordered.Move(dragged->game,library.visible[*to]);
                    Write("game_order",GameLibrary::Encode(reordered.order));
                    library=std::move(reordered);
                }
            }else if(click)Click(p);
        });
        update();
    }
    void contextMenuEvent(QContextMenuEvent* e) override {
        if(big)return;
        GameMenu(At(e->pos()),e->globalPos());
    }
    void ApplyVersion(size_t index,const VersionAction& action) {
            if(child.state()!=QProcess::NotRunning || renderer.providers.install || (renderer.pageView && !action.install))return;
            const auto& edition=LauncherCatalogue()[index];
            if(action.install) {
                renderer.providers.Install(options.root,*action.provider);
                installCard=index;
                renderer.RefreshVersions();
                providerTimer.start(500);
                update();
                return;
            }
            const bool sdoj=edition.id=="sdoj";
            const auto id=action.provider?action.provider->id:"evac";
            const IniEdit edit=sdoj?IniEdit{"game.sdoj","eandis",action.provider?"true":"false"}:
                IniEdit{"game."+std::string(edition.id),kProviderKey,id,id=="evac"};
            UpdateConfig(options.root,Ini::ReadText(EnsureConfig(options.root)),{&edit,1});
            if(sdoj)eandis=action.provider!=nullptr;
            else {
                rows[index].provider=action.provider;
                rows[index].configuredProvider=action.provider!=nullptr;
                if(index==selected)display.setEnabled(!action.provider);
                RefreshCard(index);
            }
            update();
    }
    void ToggleSide() {
        if(renderer.sideView){renderer.CloseSide();return;}
        if(child.state()==QProcess::NotRunning)ShowSide();
    }
    void ShowSide() {
        if(library.visible.empty() || big || renderer.pageView)return;
        renderer.GamePage(this,0,selected,rows[selected],eandis,false,options.root,
            [this,index=selected](VersionAction action){Guard([&]{ApplyVersion(index,action);});});
    }
    void GameMenu(std::optional<size_t> game,QPoint at,ExternalControl entry=ExternalControl::None) {
        if(!game)return;
        const bool direct=entry!=ExternalControl::None;
        QMenu context(this);
        context.setStyleSheet(renderer.SettingsStyle());
        const auto& edition=LauncherCatalogue()[*game];
        const auto& row=rows[*game];
        auto* details=direct?nullptr:context.addAction(T(L"游戏数据详情"));
        if(details)details->setEnabled(!edition.coming_soon);
        auto* visibility=direct?nullptr:context.addAction(T(library.Hidden(*game)?L"取消隐藏":L"隐藏游戏"));
        auto* page=direct?nullptr:context.addAction(T(L"游戏详情"));
        auto* chosen=direct?nullptr:context.exec(at);
        if(!direct && !chosen)return;
        if(direct || chosen==page)Guard([&]{
            if(renderer.pageView)return;
            renderer.CloseSide();
            poll.stop();
            nickname.hide();save.hide();display.hide();scroll.hide();
            const auto restore=qScopeGuard([&]{
                if(controller)controller->Reset();
                SyncInputTimer();
                Reflow();
            });
            QTimer pagePoll;
            connect(&pagePoll,&QTimer::timeout,this,[this]{
                if(controller && isActiveWindow())renderer.PageInput(controller->Poll());
            });
            const auto syncPage=[&]{
                if(controller && QGuiApplication::applicationState()==Qt::ApplicationActive)pagePoll.start(16);
                else pagePoll.stop();
            };
            connect(qApp,&QGuiApplication::applicationStateChanged,&pagePoll,syncPage);
            syncPage();
            const auto result=renderer.GamePage(this,0,*game,row,eandis,big,options.root,{},entry);
            pagePoll.stop();
            if(result)ApplyVersion(*game,*result);
        });
        else if(chosen==details)Guard([&]{
            const auto body=GameDataDetails(options.root,LauncherCatalogue()[*game],rows[*game],language);
            Inform(T(L"游戏数据详情"),Label(body));

        });
        else if(chosen==visibility)Guard([&]{
            auto next=library;
            next.SetHidden(*game,!library.Hidden(*game));
            Write("hidden_games",GameLibrary::Encode(next.hidden));
            library=std::move(next);RepairSelection();Reflow();RevealSelection();
        });
    }
};
} // namespace

int main(int argc,char** argv) {
    try {
        const auto options=Arguments(argc,argv);
        try {
            nativeRegistry=ReadRegistry(options.root,Catalogue());
        } catch(const std::exception& error) {
            std::fprintf(stderr,"Ignoring user-data/providers.json: %s\n",error.what());
            for(const auto& p:BundledProviders())if(p.adapter==Adapter::Native)nativeRegistry.providers.push_back(p);
        }
        if(options.preview.empty()) {
            cave::launcher::update::RecoverProgram(options.root);
            if(options.data.empty()) cave::launcher::reports::PruneLogs(options.root);
            try {backup::UpgradeConfig(options.root);}
            catch(const std::exception& e){std::fprintf(stderr,"Config migration: %s\n",e.what());}
        }
        if(!options.game.empty()) {
            try {
                auto command=LaunchCommand(options.root,FindLauncherGame(options.game),options.profile,options.data,96,options.watch);
                if(command.externalSession){QCoreApplication app(argc,argv);return RunExternal(command);}
                auto arguments=command.Argv();
                std::filesystem::current_path(command.directory);
                if(!command.controllerConfig.empty() && setenv("SDL_GAMECONTROLLERCONFIG",command.controllerConfig.c_str(),1)!=0)
                    throw std::runtime_error(std::strerror(errno));
                execv(arguments.front(),arguments.data());
                throw std::runtime_error(command.arguments.front()+": "+std::strerror(errno));
            } catch (const std::exception& e) {
                try { reports::RecordLaunchFailure(options.root,options.game,e.what()); }
                catch (const std::exception&) { /* Preserve the original launch error. */ }
                throw;
            }
        }
        QApplication app(argc,argv);
        const auto fonts=QCoreApplication::applicationDirPath()+"/share/fonts/";
        QFontDatabase::addApplicationFont(fonts+"NotoSansCJK-Regular.ttc");
        Library library(options,Ini::Load(EnsureConfig(options.root)));
        if(!options.preview.empty()){library.Preview();return 0;}
        library.Open();
        return app.exec();
    }catch(const std::exception& ex){std::fprintf(stderr,"%s\n",ex.what());return 2;}
}
