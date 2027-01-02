#include "launcher/log_retention.h"
#include "launcher/sdoj_playback.h"
#include <QTemporaryDir>
#include "launcher/ps2_save.h"
#include "common/catalogue.h"
#include "common/verification_cache.h"
#include "common/ini.h"
#include "common/launch.h"
#include "common/data_import.h"
#include "common/daioujou_music.h"
#include "launcher/arrange_status.h"
#include "common/settings.h"
#include "artwork.h"
#include "launcher/window_size.h"
#include "launcher/strings.h"
#include "launcher/preferences.h"
#include "launcher/game_library.h"
#include "launcher/data_state.h"
#include "launcher/single_instance.h"
#include "launcher/update_check.h"
#include "launcher/program_update.h"
#include "launcher/log_upload.h"
#include "launcher/input_settings.h"
#include "launcher/big_picture.h"
#include "launcher/sdoj_recomp.h"
#include "common/config_update.h"
#include "common/controller_bindings.h"
#include <Windows.h>
#include <hidusage.h>
#include <windowsx.h>
#include "launcher/library_view.h"
#include "launcher/desktop_frame.h"
#include "launcher/library_scan.h"
#include "launcher/online_catalogue.h"
#include <QApplication>
#include <shellapi.h>
#include "launcher/player_backup.h"
#include "launcher/dialogs.h"
#include <QWindow>
#include <QMenu>
#include "dialogs.h"
#include <QVBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QPlainTextEdit>
#include <QScopeGuard>
#include <dwmapi.h>
#include <uxtheme.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <commctrl.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <fstream>
#include <memory>
#include <map>
#include <mutex>
#include <numeric>
#include <optional>
#include <string>
#include <stdexcept>
#include <thread>
#include <utility>

using Microsoft::WRL::ComPtr;
using namespace cave;
using cave::launcher::LauncherCatalogue;
using cave::launcher::FindLauncherGame;
using cave::launcher::FindArcadeRecomp;
using cave::launcher::BigPictureLayout;
using cave::launcher::GameExitShortcuts;
using cave::launcher::ExitKeys;
using cave::launcher::MenuKey;
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
using namespace cave::launcher;
namespace {
// SDL opens on the primary display. Use physical pixels even at fractional DPI.
SdojDesktop SdojFullscreenMode() {
  DEVMODEW mode{};
  mode.dmSize=sizeof(mode);
  if(EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&mode))
    return {mode.dmPelsWidth,mode.dmPelsHeight};
  return {unsigned(GetSystemMetrics(SM_CXSCREEN)),unsigned(GetSystemMetrics(SM_CYSCREEN))};
}
constexpr UINT kInspectionDone=WM_APP+5;
constexpr UINT kWorkDone=WM_APP+1;
constexpr UINT kCopyProgress=WM_APP+2;
// Select grayscale rasterization for this Qt instance only. Keep child games' environments intact.
struct LauncherQtArgs {
  int argc=qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")?3:1;
  char program[32]="EVAC PC LABEL";
  char platform[16]="-platform";
  char backend[32]="windows:fontengine=freetype";
  char* argv[4]{program,platform,backend,nullptr};
  LauncherQtArgs(){if(argc==1)argv[1]=nullptr;}
};
constexpr UINT kShowFirstDisplayChoice=WM_APP+4;
constexpr UINT_PTR kChildTimer=1;
constexpr UINT_PTR kUpdateTimer=2;
constexpr auto kUpdateRefreshInterval=std::chrono::minutes(15);
constexpr UINT_PTR kMenuControllerTimer=3;
constexpr UINT kMenuPollInterval=16;
constexpr int kFullscreenControl=101,kNicknameControl=102,kSaveControl=103;
constexpr wchar_t kWindowClass[]=L"EVACPCLabel.Launcher.v1";
constexpr wchar_t kWindowTitle[]=L"EVAC PC LABEL";
HICON BrandIcon(HINSTANCE instance,int size) {
  const auto icon=static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(cave::launcher::kAppIconResource),
      IMAGE_ICON,size,size,LR_SHARED));
  if(!icon)throw std::runtime_error("Cannot load the embedded launcher icon");
  return icon;
}
using cave::launcher::Language;
namespace update=cave::launcher::update;
Language language=cave::launcher::kDefaultLanguage;
const wchar_t* T(std::wstring_view key) {return cave::launcher::Translate(language,key);}
std::wstring DisplayLabel(DisplaySelection display) {
  return display.fullscreen?T(L"全屏"):std::to_wstring(display.width)+L" × "+std::to_wstring(display.height);
}
void Check(HRESULT status,const char* operation) {
  if (FAILED(status)) throw std::runtime_error(std::string(operation)+" (HRESULT "+std::to_string(static_cast<unsigned>(status))+")");
}
std::wstring Wide(std::string_view text) {return FromUtf8(text).native();}
// Keep the existing choices, button IDs and safe defaults, but draw the
// prompt with the same Qt palette as the library.
HRESULT RunLauncherPrompt(const LibraryRenderer& renderer,const TASKDIALOGCONFIG& spec,int& result) {
  auto host=std::unique_ptr<QWindow>(QWindow::fromWinId(WId(spec.hwndParent)));
  if(!host)return E_FAIL;
  QDialog panel(nullptr,Qt::Dialog|Qt::FramelessWindowHint);
  panel.setAttribute(Qt::WA_QuitOnClose,false);
  panel.setWindowTitle(QString::fromWCharArray(spec.pszWindowTitle));
  panel.setObjectName("preferences");
  panel.setStyleSheet(renderer.SettingsStyle());
  panel.setFont(LauncherFont(language));
  auto* layout=new QVBoxLayout(&panel);
  layout->setContentsMargins(24,20,24,20);
  layout->setSpacing(14);
  auto* title=new QLabel(QString::fromWCharArray(spec.pszMainInstruction));
  title->setTextFormat(Qt::PlainText);
  title->setWordWrap(true);title->setObjectName("title");
  layout->addWidget(title);
  auto* text=new QPlainTextEdit;
  text->setReadOnly(true);
  text->setPlainText(QString::fromWCharArray(spec.pszContent));
  text->setMinimumHeight(110);
  layout->addWidget(text,1);
  if(spec.pszExpandedInformation) {
    auto* details=new QPushButton(QString::fromWCharArray(spec.pszCollapsedControlText));
    details->setCheckable(true);
    layout->addWidget(details);
    auto* info=new QPlainTextEdit;
    info->setReadOnly(true);
    info->setPlainText(QString::fromWCharArray(spec.pszExpandedInformation));
    layout->addWidget(info,2);
    info->hide();
    QObject::connect(details,&QPushButton::toggled,&panel,[=](bool on){
      details->setText(QString::fromWCharArray(on?spec.pszExpandedControlText:spec.pszCollapsedControlText));
      info->setVisible(on);
    });
    details->setChecked(bool(spec.dwFlags&TDF_EXPANDED_BY_DEFAULT));
  }
  auto* row=new QHBoxLayout;
  layout->addLayout(row);
  row->addStretch();
  auto add=[&](int id,const wchar_t* label) {
    auto* button=new QPushButton(QString::fromWCharArray(label));
    button->setAutoDefault(false);
    if(id==IDYES || id==IDOK)button->setObjectName("primary");
    if(id==spec.nDefaultButton){button->setDefault(true);button->setFocus();}
    QObject::connect(button,&QPushButton::clicked,&panel,[&panel,id]{panel.done(id);});
    row->addWidget(button);
  };
  for(UINT i=0;i<spec.cButtons;++i)add(spec.pButtons[i].nButtonID,spec.pButtons[i].pszButtonText);
  if(spec.dwCommonButtons&TDCBF_CLOSE_BUTTON)add(IDCLOSE,T(L"关闭"));
  panel.winId();
  panel.windowHandle()->setTransientParent(host.get());
  panel.resize(QSize(560,spec.pszExpandedInformation?440:310).boundedTo(host->size()));
  panel.move(host->mapToGlobal(QPoint((host->width()-panel.width())/2,(host->height()-panel.height())/2)));
  const bool enabled=IsWindowEnabled(spec.hwndParent);
  if(enabled)EnableWindow(spec.hwndParent,FALSE);
  auto restore=qScopeGuard([&]{
    if(enabled && IsWindow(spec.hwndParent)){EnableWindow(spec.hwndParent,TRUE);SetForegroundWindow(spec.hwndParent);}
  });
  result=panel.exec();
  return S_OK;
}
auto launcherPrompt=&RunLauncherPrompt;
void StartupNotice(const std::wstring& text) {
  LauncherQtArgs args;
  std::unique_ptr<QApplication> qt;
  if(!qApp)qt=std::make_unique<QApplication>(args.argc,args.argv);
  LibraryRenderer display(language);
  Notice notice(nullptr,display.SettingsStyle(),"EVAC PC LABEL",QString::fromStdWString(text));
  notice.add(DialogText(language,"关闭","Close","閉じる","닫기"));
  notice.exec();
}
void Error(HWND window,std::string_view message,const LibraryRenderer* renderer=nullptr) {
  std::wstring value;
  try {value=Wide(message.size()<16000?message:std::string_view("Error message is too long; check the log."));}
  catch (...) {value=T(L"无法显示详细信息，请检查日志。");}
  const auto* title=T(L"操作失败。详细信息：\n\n");
  if(renderer && qApp && IsWindow(window)) {
    TASKDIALOGCONFIG spec{};
    spec.cbSize=sizeof(spec);
    spec.hwndParent=window;
    spec.pszWindowTitle=kWindowTitle;
    spec.pszMainInstruction=title;
    spec.pszContent=value.c_str();
    spec.dwCommonButtons=TDCBF_CLOSE_BUTTON;
    spec.nDefaultButton=IDCLOSE;
    int result{};
    if(SUCCEEDED(launcherPrompt(*renderer,spec,result)))return;
  }
  // Startup failures can occur before the Qt application or host exists.
  value=std::wstring(title)+value;
  StartupNotice(value);
}
bool ConfirmNickname(const LibraryRenderer& renderer,HWND window,const std::wstring& details) {
  if(details.empty())return true;
  const TASKDIALOG_BUTTON buttons[]{{IDCANCEL,T(L"返回修改")},{IDYES,T(L"仍然保存")}};
  TASKDIALOGCONFIG dialog{};dialog.cbSize=sizeof(dialog);
  dialog.hwndParent=window;dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
  dialog.pszWindowTitle=kWindowTitle;dialog.pszMainIcon=TD_WARNING_ICON;
  dialog.pszMainInstruction=T(L"确认排行榜昵称");dialog.pszContent=T(L"部分游戏无法原样显示此昵称。完整昵称仍会保留。");
  dialog.pszExpandedInformation=details.c_str();dialog.pszExpandedControlText=T(L"隐藏详情");
  dialog.pszCollapsedControlText=T(L"查看游戏内显示详情");
  dialog.dwFlags|=TDF_EXPANDED_BY_DEFAULT;
  dialog.cButtons=UINT(std::size(buttons));dialog.pButtons=buttons;dialog.nDefaultButton=IDCANCEL;
  int result=IDCANCEL;
  Check(launcherPrompt(renderer,dialog,result),"Show nickname warning");
  return result==IDYES;
}
fs::path ExecutableDirectory() {
  std::wstring value(32768,L'\0');
  const auto length=GetModuleFileNameW(nullptr,value.data(),DWORD(value.size()));
  if (!length || length>=value.size()) throw std::runtime_error("Cannot locate launcher executable");
  value.resize(length);return fs::path(value).parent_path();
}
fs::path DefaultRoot() {
  return fs::canonical(ExecutableDirectory());
}
void OpenPath(HWND window,const fs::path& path) {
  if (reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
    throw std::runtime_error("Cannot open the selected file or directory");
}
bool IsGameWindow(HWND window,DWORD pid) {
  DWORD owner{};
  return window && pid && GetWindowThreadProcessId(window,&owner) && owner==pid &&
      IsWindowVisible(window) && !IsIconic(window) && !GetWindow(window,GW_OWNER) &&
      !(GetWindowLongPtrW(window,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE));
}
HWND VisibleGameWindow(DWORD pid) {
  struct Search { DWORD pid; HWND result; } search{pid,nullptr};
  EnumWindows([](HWND window,LPARAM parameter)->BOOL {
    auto& search=*reinterpret_cast<Search*>(parameter);
    if(!IsGameWindow(window,search.pid))return TRUE;
    search.result=window;
    return FALSE;
  },reinterpret_cast<LPARAM>(&search));
  return search.result;
}
// Minimized windows and owned dialogs also count: the external game can still
// be interactive even when its original render window has gone away.
bool AllProcessWindowsClosed(DWORD pid) {
  return EnumWindows([](HWND window,LPARAM process)->BOOL {
    DWORD owner{};
    GetWindowThreadProcessId(window,&owner);
    return owner!=static_cast<DWORD>(process) || !IsWindowVisible(window);
  },pid)!=FALSE;
}
fs::path LogDirectory(const fs::path& root) {
  const auto directory=DataChild(root,"logs");
  const auto ini=Ini::Load(ConfigPath(root));
  for (const auto& game:LauncherCatalogue()) {
    const auto data=Resolve(root,ini.DataDirectory(game));
    if (Within(directory,data) || Within(data,directory))
      throw std::runtime_error("Launcher logs overlap a read-only game-data directory");
  }
  return directory;
}
void Log(const fs::path& root,std::string_view message) {
  try {
    const auto directory=DataChild(LogDirectory(root),"launcher");
    fs::create_directories(directory);
    std::ofstream stream(directory/("run-"+std::to_string(GetCurrentProcessId())+".log"),std::ios::app);
    SYSTEMTIME now{};GetSystemTime(&now);
    stream<<now.wYear<<'-'<<now.wMonth<<'-'<<now.wDay<<'T'<<now.wHour<<':'<<now.wMinute<<':'<<now.wSecond
          <<"Z "<<message<<'\n';
  } catch (...) {}
}
GameExitShortcuts ReadGameExitShortcuts(const Ini& ini,const fs::path& root,std::string_view game) {
  return cave::launcher::ReadGameExitShortcuts(ini,game,[&](std::string_view warning){Log(root,warning);});
}
bool KeyHeld(std::uint16_t key) {
  return key && (GetAsyncKeyState(key)&0x8000);
}
struct Options {
  fs::path root,data,preview;
  std::string game,profile="default",selection,watch;
  std::optional<Language> language;
  std::wstring update_action;
  unsigned long update_parent{};
  bool big_picture{};
};
LaunchSpec PrepareNativeWindows(const Provider& provider,const fs::path& root,const Ini& ini,
                                std::string_view profile,const fs::path& data,std::string_view watch={}) {
  const auto& game=FindLauncherGame(provider.edition);
  if(profile!="default")throw std::runtime_error("External provider uses its own saves, --profile is not supported");
  if(game.backend!="external" && !PackageIncludesGame(root,game.id))
    throw std::runtime_error("This build does not include this game");
  const auto plan=InspectNative(provider,root,data.empty()?ini.DataDirectory(game):data,!data.empty(),&ini);
  LaunchSpec spec;
  spec.game=game.id;
  spec.paths=Paths(root,game.id,plan.data);
  spec.executable=plan.program;
  spec.verification="native provider "+provider.id;
  spec.community_context=ProviderSession(provider,ini,root,watch);
  if(!plan.argument.empty()) {
    ValidateOutputs(spec.paths);
    spec.arguments.push_back(FromUtf8(plan.argument).native());
  }
  return spec;
}

Options Arguments() {
  Options options;options.root=DefaultRoot();
  int count{};auto arguments=CommandLineToArgvW(GetCommandLineW(),&count);
  if (!arguments) throw std::runtime_error("Cannot parse launcher arguments");
  try {
    for (int index=1;index<count;++index) {
      const std::wstring_view key=arguments[index];
      if (key==L"--big-picture") {options.big_picture=true;continue;}
      if (++index>=count) throw std::runtime_error("Expected a value after launcher option");
      const auto value=arguments[index];
      if (key==L"--root") options.root=value;
      else if (key==L"--game") options.game=Utf8(value);
      else if (key==L"--select") options.selection=Utf8(value);
      else if (key==L"--watch") options.watch=Utf8(value);
      else if (key==L"--profile") options.profile=Utf8(value);
      else if (key==L"--data-dir") options.data=value;
      else if (key==L"--render-preview") options.preview=value;
      else if (key==L"--language") options.language=cave::launcher::ParseLanguage(Utf8(value));
      else if (key==L"--apply-update") options.update_action=value;
      else if (key==L"--update-parent") {
        const std::wstring_view pid=value;
        if(pid.empty() || pid.find_first_not_of(L"0123456789")!=pid.npos)
          throw std::runtime_error("Invalid update parent process");
        options.update_parent=std::stoul(value);
      }
      else throw std::runtime_error("Unknown launcher option");
    }
  } catch (...) {LocalFree(arguments);throw;}
  LocalFree(arguments);
  options.root=fs::canonical(options.root);
  if(options.update_action.empty()!=(!options.update_parent) ||
     (!options.update_action.empty() && (!options.game.empty() || !options.preview.empty())))
    throw std::runtime_error("Invalid update worker options");
  if (options.big_picture && (!options.game.empty() || !options.update_action.empty()))
    throw std::runtime_error("--big-picture opens the graphical launcher");
  if(!options.watch.empty() && (options.game.empty() || options.profile!="default" || !options.preview.empty() || !options.data.empty()))
    throw std::runtime_error("Replay requires a game and the default profile");
  if (!options.data.empty() && options.game.empty()) throw std::runtime_error("--data-dir requires --game");
  if(options.update_action.empty()) {
    try {nativeRegistry=ReadRegistry(options.root,Catalogue());}
    catch(const std::exception& error) {
      for(const auto& p:BundledProviders())if(p.adapter==Adapter::Native)nativeRegistry.providers.push_back(p);
      Log(options.root,"Ignoring user-data/providers.json: "+std::string(error.what()));
    }
  }
  if (!options.game.empty()) (void)FindLauncherGame(options.game);
  if (!options.selection.empty()) (void)FindLauncherGame(options.selection);
  if (!options.game.empty() && !options.selection.empty())throw std::runtime_error("Use --game to launch directly, or --select to open the launcher");
  return options;
}
RECT FitToWorkArea(RECT bounds) {
  MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
  if(!GetMonitorInfoW(MonitorFromRect(&bounds,MONITOR_DEFAULTTONEAREST),&monitor))return bounds;
  const auto& work=monitor.rcWork;
  const auto width=std::min(bounds.right-bounds.left,work.right-work.left);
  const auto height=std::min(bounds.bottom-bounds.top,work.bottom-work.top);
  const auto left=std::clamp(bounds.left,work.left,work.right-width);
  const auto top=std::clamp(bounds.top,work.top,work.bottom-height);
  return {left,top,left+width,top+height};
}
void FitInitialWindow(HWND window,std::optional<cave::launcher::WindowSize> saved={},
                      std::size_t games=LauncherCatalogue().size()) {
  MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
  if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor))
    throw std::runtime_error("Cannot read launcher monitor work area");
  const auto dpi=GetDpiForWindow(window);
  const RECT frame{0,0,2,DesktopFrame::Height(dpi)+1};
  const auto& work=monitor.rcWork;
  const auto scale=float(dpi)/96;
  const auto automatic=[&](std::size_t count) {
    return cave::launcher::InitialCoverWindowSize(work.right-work.left,work.bottom-work.top,dpi,
        frame.right-frame.left,frame.bottom-frame.top,count);
  };
  auto size=automatic(games);
  if(saved) {
    bool old_default=false;
    // Launcher versions before the arcade entry persisted their automatic grid bounds in DIPs.
    if(games>Catalogue().size()) {
      const auto previous=automatic(Catalogue().size());
      old_default=std::abs(std::lround(previous.width/scale)-saved->width)<=2 &&
                  std::abs(std::lround(previous.height/scale)-saved->height)<=2;
    }
    if(!old_default)
      size=cave::launcher::RestoreWindowSize(*saved,work.right-work.left,work.bottom-work.top,dpi);
  }
  SetWindowPos(window,nullptr,work.left+(work.right-work.left-size.width)/2,
      work.top+(work.bottom-work.top-size.height)/2,size.width,size.height,SWP_NOZORDER|SWP_NOACTIVATE);
}
struct Work {
  std::atomic<bool> alive{true};
  std::atomic<bool> cancelled{false};
  std::atomic<uint64_t> copied{},total{};
  std::optional<daioujou::ArrangeStatus> arrange;
  std::optional<LaunchSpec> launch;
  std::optional<bool> arcade_fullscreen;
  std::optional<GameExitShortcuts> game_exit_shortcuts;
  std::optional<CopyResult> copy_result;
  std::string error;
  bool starting{},copying{},external{};
  size_t selected{};
};
class RunningGame {
 public:
  explicit RunningGame(fs::path directory):root(std::move(directory)){}
  void ResetGameExit() {
    game_exit_window=nullptr;
    if(menu_controller)menu_controller->ResetGameExit();
  }
  HWND FocusedGameExitWindow() const {
    if(!game_exit_shortcuts || !child)return nullptr;
    const auto foreground=GetForegroundWindow();
    return IsGameWindow(foreground,child->pid())?foreground:nullptr;
  }
  void RequestGameExit(HWND game,cave::launcher::reports::CloseShortcut source) {
    if(PostMessageW(game,WM_CLOSE,0,0)) {
      if(close_shortcut==cave::launcher::reports::CloseShortcut::None)close_shortcut=source;
      if(external_session && active_game=="sdoj")eandis_exit_requested=true;
      Log(root,"game-shortcut-close game="+active_game+" input="+cave::launcher::reports::ShortcutName(source)+" pid="+std::to_string(child->pid()));
    }
    else Log(root,"Cannot close game window (Windows error "+std::to_string(GetLastError())+")");
    ResetGameExit();
  }
  void SetGameExitKeyboard(bool enabled) {
    if(game_exit_keyboard==enabled)return;
    const RAWINPUTDEVICE device{HID_USAGE_PAGE_GENERIC,HID_USAGE_GENERIC_KEYBOARD,
                                DWORD(enabled?RIDEV_INPUTSINK:RIDEV_REMOVE),enabled?hwnd:nullptr};
    if(RegisterRawInputDevices(&device,1,sizeof(device)))game_exit_keyboard=enabled;
    else Log(root,"Cannot change game exit keyboard registration (Windows error "+std::to_string(GetLastError())+")");
  }
  void GameExitKey(std::uint16_t key,bool released) {
    if(!game_exit_shortcuts || !key)return;
    const auto& keys=game_exit_shortcuts->keyboard;
    const auto bound=std::ranges::find(keys,cave::launcher::ExitVirtualKey(key));
    if(bound==keys.end())return;
    const auto pressed=[&]{return exit_keys_down[0] && (!keys[1] || exit_keys_down[1]);};
    const bool was_down=pressed();
    exit_keys_down[bound-keys.begin()]=!released;
    if(!was_down && pressed()) {
      if(const auto game=FocusedGameExitWindow())RequestGameExit(game,cave::launcher::reports::CloseShortcut::Keyboard);
    }
  }
  void RawGameExitInput(HRAWINPUT handle) {
    if(!game_exit_keyboard || !game_exit_shortcuts)return;
    RAWINPUT input{};
    UINT size=sizeof(input);
    if(GetRawInputData(handle,RID_INPUT,&input,&size,sizeof(RAWINPUTHEADER))!=UINT(-1) && input.header.dwType==RIM_TYPEKEYBOARD)
      GameExitKey(input.data.keyboard.VKey,(input.data.keyboard.Flags&RI_KEY_BREAK)!=0);
  }
  void GameExitTick() {
    if(!menu_controller || !game_exit_shortcuts ||
        (game_exit_shortcuts->buttons.empty() && game_exit_shortcuts->controller_bindings.empty()))return;
    const auto game=FocusedGameExitWindow();
    if(game!=game_exit_window) {
      ResetGameExit();
      game_exit_window=game;
    }
    if(game && menu_controller->PollGameExit(*game_exit_shortcuts))RequestGameExit(game,cave::launcher::reports::CloseShortcut::Controller);
  }
  void FinishEandisExit(ULONGLONG now) {
    if(!eandis_exit_requested || eandis_exit_finished || !child || !external_session || active_game!="sdoj")return;
    const auto writes=child->WriteOperations();
    if(!writes || !AllProcessWindowsClosed(child->pid())) {
      eandis_quiet_since=0;
      return;
    }
    if(!eandis_quiet_since || eandis_writes!=*writes) {
      eandis_quiet_since=now;
      eandis_writes=*writes;
      return;
    }
    if(now-eandis_quiet_since>=10000 && child->Terminate(ERROR_CANCELLED)) {
      eandis_exit_finished=true;
      Log(root,"eandis-exit-cleanup pid="+std::to_string(child->pid())+" windows=0 quiet_ms="+std::to_string(now-eandis_quiet_since));
    }
  }
  void StartExitMonitor(std::optional<GameExitShortcuts> bindings) {
    game_exit_shortcuts=std::move(bindings);
    if(!game_exit_shortcuts)return;
    ResetGameExit();
    const auto& keys=game_exit_shortcuts->keyboard;
    std::ranges::transform(keys,exit_keys_down.begin(),KeyHeld);
    SetGameExitKeyboard(keys[0]!=0);
  }
  void WaitDirect(GameExitShortcuts bindings) {
    if(!bindings.keyboard[0] && bindings.buttons.empty() && bindings.controller_bindings.empty()) {
      child->Wait();
      return;
    }
    WNDCLASSW wc{};
    wc.lpfnWndProc=DirectInputWindow;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"EVACPCLabel.DirectGameInput";
    if(RegisterClassW(&wc) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS)
      hwnd=CreateWindowExW(0,wc.lpszClassName,nullptr,0,0,0,0,0,HWND_MESSAGE,nullptr,wc.hInstance,this);
    if(!hwnd) {
      Log(root,"Game exit shortcuts unavailable (Windows error "+std::to_string(GetLastError())+")");
      child->Wait();
      return;
    }
    const auto destroy=[](HWND w){DestroyWindow(w);};
    const std::unique_ptr<std::remove_pointer_t<HWND>,decltype(destroy)> window(hwnd,destroy);
    if(!bindings.buttons.empty() || !bindings.controller_bindings.empty()) {
      try {menu_controller=std::make_unique<cave::launcher::MenuController>();}
      catch(const std::exception& e){Log(root,e.what());}
    }
    StartExitMonitor(std::move(bindings));
    const std::unique_ptr<void,decltype(&CloseHandle)> process(OpenProcess(SYNCHRONIZE,FALSE,child->pid()),CloseHandle);
    const HANDLE waitHandle=process.get();
    for(;;) {
      const DWORD timeout=menu_controller?kMenuPollInterval:(eandis_exit_requested || !waitHandle)?250:INFINITE;
      const auto wait=MsgWaitForMultipleObjectsEx(waitHandle?1:0,&waitHandle,timeout,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
      if(waitHandle?wait==WAIT_OBJECT_0:child->ExitCode().has_value())break;
      if(wait==WAIT_FAILED) {
        Log(root,"Game input wait failed (Windows error "+std::to_string(GetLastError())+")");
        child->Wait();
        break;
      }
      MSG message{};
      while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
      GameExitTick();
      if(eandis_exit_requested && !eandis_exit_finished)FinishEandisExit(GetTickCount64());
    }
    SetGameExitKeyboard(false);
  }
  static LRESULT CALLBACK DirectInputWindow(HWND window,UINT msg,WPARAM first,LPARAM second) {
    if(msg==WM_NCCREATE) {
      const auto data=reinterpret_cast<CREATESTRUCTW*>(second)->lpCreateParams;
      SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(data));
    }
    if(msg==WM_INPUT) {
      auto* running=reinterpret_cast<RunningGame*>(GetWindowLongPtrW(window,GWLP_USERDATA));
      if(running)running->RawGameExitInput(reinterpret_cast<HRAWINPUT>(second));
    }
    return DefWindowProcW(window,msg,first,second);
  }
  HWND hwnd{};
  std::unique_ptr<cave::launcher::MenuController> menu_controller;
  std::optional<GameExitShortcuts> game_exit_shortcuts;
  HWND game_exit_window{};
  cave::launcher::reports::CloseShortcut close_shortcut{};
  bool eandis_exit_requested{},eandis_exit_finished{};
  ULONGLONG eandis_quiet_since{},eandis_writes{};
  bool game_exit_keyboard{};
  std::array<bool,2> exit_keys_down{};
  std::optional<ChildProcess> child;
  std::optional<GameSession> external_session;
  std::string active_game;
 private:
  fs::path root;
};

class App : public RunningGame {
 public:
  explicit App(Options settings):RunningGame(settings.root),options(std::move(settings)),rows(LauncherCatalogue().size()) {
    const auto ini=Ini::Load(EnsureConfig(options.root));
    for(size_t i=0;i<rows.size();++i) {
      rows[i].inspection.game=LauncherCatalogue()[i].id;
      rows[i].inspection.state="checking";
    }
    sdoj_external=cave::launcher::ReadSdojRecomp(ini);
    selected=cave::launcher::InitialSelection(ini,options.selection);
    library=cave::launcher::GameLibrary(ini);
    if(!options.selection.empty() && library.Hidden(selected)) {
      library.show_hidden=true;
      library.Rebuild();
    }
    if(library.Hidden(selected) && !library.show_hidden && !library.visible.empty())selected=library.visible.front();
    layout.game_count=library.visible.size();
    options.big_picture=options.big_picture||cave::launcher::ReadBigPicture(ini);
    big_picture_mode=cave::launcher::ReadBigPictureMode(ini);
    saved_window_size=cave::launcher::ReadWindowSize(ini);
    language=options.language.value_or(cave::launcher::ReadLanguage(ini));
    ApplyLauncherFont(language);
  }
  ~App() {renderer.CloseSide();if(scanWorker.joinable())scanWorker.join();if(work)work->alive=false;if(worker.joinable())worker.detach();}
  void SaveUpdateState() noexcept {
    try {update::Save(options.root,update_state);}
    catch(const std::exception& error){Log(options.root,error.what());}
  }
  void RefreshUpdates() {
    update_auto=false;
    try {
      update_auto=update::Enabled(Ini::Load(ConfigPath(options.root)));
      if(update_auto && !update_request && update::ParseVersion(cave::launcher::kProductVersion) && update::Due(update_state,update::Now()))
        update_request.emplace(update_fetch);
    }catch(const std::exception& error){Log(options.root,error.what());}
  }
  void StartUpdates() {
    packaged_update=update::PackagedInstallation(options.root,cave::launcher::kProductVersion);
    update_state=update::Load(options.root);RefreshUpdates();
    renderer.installVersion=[this](size_t index,const Provider& provider) {
      ApplyVersion(index,{&provider,{},false,true});
    };
    renderer.providers.Check(options.root,update_auto);
    if(update_auto && check_catalogue)RefreshCatalogue(options.root);
    next_update_refresh=std::chrono::steady_clock::now()+kUpdateRefreshInterval;
    SetTimer(hwnd,kUpdateTimer,500,nullptr);
  }
  bool HasUpdate() const {return update_state.latest && update::Newer(cave::launcher::kProductVersion,*update_state.latest);}
  // The red dot marks any newer release, not only a finished download, so a
  // slow or interrupted download never hides that an update exists.
  bool UpdateVisible() const {return update_auto && HasUpdate();}
  bool ProgramReady() const {
    return update_auto && HasUpdate() && ready_program && ready_program->tag==update_state.latest->tag &&
           ready_program->program==update_state.latest->program;
  }
  void ShowUpdate() {
    if(update_dialog || child || busy || close_requested || !HasUpdate())return;
    const bool ready=ProgramReady();
    if(ready && GameIsRunning(options.root))return;
    update_dialog=true;struct Guard{bool& value;~Guard(){value=false;}} guard{update_dialog};
    const auto release=*update_state.latest;
    const auto title=std::wstring(ready?T(L"可更新到 "):T(L"发现新版本 "))+Wide(release.tag);
    const auto instruction=ready?T(L"重启启动器以安装更新。"):T(L"发布页提供更新说明和下载。");
    auto notes=Wide(release.notes);
    size_t cut=0,lines=0;
    for(;cut<notes.size() && cut<800 && lines<12;++cut)if(notes[cut]==L'\n')++lines;
    if(cut<notes.size()) {
      if(cut && notes[cut-1]>=0xd800 && notes[cut-1]<=0xdbff)--cut;
      notes.resize(cut);notes+=L"\n…";
    }
    const TASKDIALOG_BUTTON buttons[]{{IDYES,ready?T(L"重启并更新"):T(L"打开发布页")},{IDCANCEL,T(L"关闭")}};
    TASKDIALOGCONFIG dialog{};dialog.cbSize=sizeof(dialog);dialog.hwndParent=hwnd;
    dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
    dialog.pszWindowTitle=kWindowTitle;dialog.pszMainInstruction=title.c_str();dialog.pszContent=instruction;
    if(!notes.empty()) {
      dialog.pszExpandedInformation=notes.c_str();
      dialog.pszExpandedControlText=T(L"收起更新说明");
      dialog.pszCollapsedControlText=T(L"查看更新说明");
    }
    dialog.cButtons=UINT(std::size(buttons));dialog.pButtons=buttons;dialog.nDefaultButton=IDCANCEL;
    dialog.cxWidth=420;int result=IDCANCEL;
    Check(launcherPrompt(renderer,dialog,result),"Show update notice");
    if(ready) {
      if(result==IDYES && !GameIsRunning(options.root) && SavePreferences()) {
        update::Save(options.root,update_state);
        start_update_worker(options.root,Wide(release.tag));
        close_requested=true;
        PostMessageW(hwnd,WM_CLOSE,0,0);
      }
      return;
    }
    // Only a successfully displayed dialog counts as a reminder. Fetching,
    // caching and deferring while a game runs never mark the release as shown.
    update_state.notified.insert(release.tag);SaveUpdateState();
    if(result==IDYES && update::Trusted(release))OpenPath(hwnd,FromUtf8(release.url));
  }
  void UpdateTick() {
    if(update_dialog)return;
    auto& providers=renderer.providers;
    if(providerFailureUntil && GetTickCount64()>=providerFailureUntil) {
      if(message==providerFailure) {
        message.clear();
        InvalidateRect(hwnd,nullptr,FALSE);
      }
      providerFailureUntil=0;
    }
    if(providers.Poll()){renderer.RefreshVersions();InvalidateRect(hwnd,nullptr,FALSE);}
    if(providers.install) {
      if(auto result=providers.FinishInstall()) {
        if(result->okay) {
          message=T(L"安装完成");
          RefreshCard(install_card);
        } else {
          providerFailure=Wide(result->error);
          message=renderer.pageView || renderer.sideView?L"":providerFailure;
          providerFailureUntil=GetTickCount64()+20000;
          Log(options.root,result->error);
        }
        renderer.RefreshVersions();
        InvalidateRect(hwnd,nullptr,FALSE);
      }
      return;
    }
    // A launcher left open keeps checking; update::Due still limits requests.
    if(!update_request && std::chrono::steady_clock::now()>=next_update_refresh) {
      if(update_auto && check_catalogue)RefreshCatalogue(options.root);
      next_update_refresh=std::chrono::steady_clock::now()+kUpdateRefreshInterval;
      RefreshUpdates();
      renderer.providers.Check(options.root,update_auto,false);
    }
    if(update_request) {
      if(auto result=update_request->Poll()) {
        update_request.reset();update::Apply(update_state,*result,update::Now());SaveUpdateState();
        if(!result->okay)Log(options.root,"update-check: "+result->error);
        InvalidateRect(hwnd,nullptr,FALSE);
      }
    }
    if(program_download) {
      if(auto result=program_download->Poll()) {
        program_download.reset();
        if(result->okay) {
          ready_program=std::move(result->release);
          download_failed_tag.clear();
        }
        else {
          download_failed_tag=result->release ? result->release->tag : std::string{};
          program_retry=std::chrono::steady_clock::now()+std::chrono::minutes(5);
          Log(options.root,"program-update: "+result->error);
        }
        InvalidateRect(hwnd,nullptr,FALSE);
      }
    }
    const bool downloadable=packaged_update && HasUpdate() && update::TrustedProgram(*update_state.latest);
    if(update_auto && downloadable && !ProgramReady() && !program_download && !close_requested &&
       !child && !busy && std::chrono::steady_clock::now()>=program_retry) {
      program_download.emplace([root=options.root,release=*update_state.latest,download=download_program]{
        try {
          download(root,release);
          return update::Result{true,release,{}};
        }catch(const std::exception& error) {return update::Result{false,release,error.what()};}
      });
    }
    // Do not interrupt a running game, another application, minimization or an
    // in-progress nickname edit. Leave the reminder pending until the launcher
    // is in use again.
    if(BigPicture() || child || busy || close_requested || preferences_dirty || !IsWindowVisible(hwnd) || IsIconic(hwnd) || GetForegroundWindow()!=hwnd)return;
    const bool download_failed=downloadable && download_failed_tag==update_state.latest->tag;
    if(update_auto && (!downloadable || download_failed) && !update_request &&
       update::ShouldNotify(update_state,cave::launcher::kProductVersion))ShowUpdate();
  }
  void ShowDetails(size_t index) {
    const auto& game=LauncherCatalogue()[index];
    if(busy || child || game.coming_soon)return;
    const auto& row=rows[index];
    const auto body=GameDataDetails(options.root,game,row,language);
    TASKDIALOGCONFIG spec{};
    spec.hwndParent=hwnd;spec.pszWindowTitle=kWindowTitle;spec.pszMainInstruction=T(L"游戏数据详情");
    spec.pszContent=body.c_str();spec.dwCommonButtons=TDCBF_CLOSE_BUTTON;spec.nDefaultButton=IDCLOSE;
    int choice{};
    Check(launcherPrompt(renderer,spec,choice),"Game data details");
  }
  bool restoredBackup=false;
  void PersistSelection() noexcept {
    if(restoredBackup)return;
    try {cave::launcher::SaveSelection(options.root,selected,normal_window_size,BigPicture());}
    catch(const std::exception& error) {Log(options.root,error.what());}
    catch(...) {Log(options.root,"selected-game-save-failed");}
  }
  void Activate() {
    ShowWindow(hwnd,IsIconic(hwnd)?SW_RESTORE:SW_SHOW);
    if(!SetForegroundWindow(hwnd)) {
      FLASHWINFO flash{sizeof(flash),hwnd,FLASHW_TRAY,2,0};FlashWindowEx(&flash);
    }
  }
  // Use the same Qt font fallback chain as the library. GDI's HFONT holds
  // only one family, which loses the CJK face when Saira comes first.
  bool PaintPreference(HWND control,HDC dc,bool pressed=false) const {
    RECT bounds{};
    if(!GetClientRect(control,&bounds) || !bounds.right || !bounds.bottom)return false;
    const bool save=control==save_control;
    const bool enabled=IsWindowEnabled(control);
    const auto& colors=renderer.Colors();
    QImage image(bounds.right,bounds.bottom,QImage::Format_RGB32);
    if(image.isNull())return false;
    image.fill(save || !enabled?colors.background:colors.card);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::TextAntialiasing|QPainter::Antialiasing);
    const auto dpi=GetDpiForWindow(control);
    auto font=LauncherFont(language);
    font.setPixelSize(MulDiv(13,dpi,96));
    painter.setFont(font);
    if(save) {
      painter.setPen(QColor::fromRgb(GetFocus()==control?colors.selection:colors.border));
      painter.setBrush(QColor::fromRgb(enabled?colors.action:colors.disabled));
      painter.drawRect(QRectF(image.rect()).adjusted(.5,.5,-.5,-.5));
      painter.setPen(QColor::fromRgb(enabled?colors.action_text:colors.disabled_text));
      painter.drawText(image.rect().translated(0,pressed?1:0),Qt::AlignCenter|Qt::TextSingleLine,
                       QString::fromWCharArray(T(L"保存")));
    } else {
      wchar_t text[65]{};
      GetWindowTextW(control,text,65);
      painter.setPen(QColor::fromRgb(enabled?colors.text:colors.secondary));
      painter.drawText(image.rect(),Qt::AlignLeft|Qt::AlignVCenter|Qt::TextSingleLine,QString::fromWCharArray(text));
    }
    painter.end();
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=image.width();
    info.bmiHeader.biHeight=-image.height();
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    return SetDIBitsToDevice(dc,0,0,image.width(),image.height(),0,0,0,image.height(),
                              image.constBits(),&info,DIB_RGB_COLORS)!=0;
  }
  static LRESULT CALLBACK NicknameProc(HWND edit,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    // Let EDIT own its painting while typing so IME, caret and selection
    // always use the exact glyph advances Windows used for hit testing.
    if(msg==WM_PAINT && GetFocus()!=edit) {
      PAINTSTRUCT ps{};
      const auto dc=BeginPaint(edit,&ps);
      if(dc && !reinterpret_cast<App*>(data)->PaintPreference(edit,dc))
        DefSubclassProc(edit,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
      EndPaint(edit,&ps);
      return 0;
    }
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(edit,NicknameProc,id);
    const auto result=DefSubclassProc(edit,msg,wp,lp);
    if(msg==WM_SETTEXT || msg==WM_SETFOCUS || msg==WM_KILLFOCUS)InvalidateRect(edit,nullptr,FALSE);
    return result;
  }
  void CreatePreferences() {
    const auto instance=GetModuleHandleW(nullptr);
    fullscreen_control=CreateWindowExW(0,L"COMBOBOX",L"",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,
        0,0,0,0,hwnd,reinterpret_cast<HMENU>(kFullscreenControl),instance,nullptr);
    nickname_control=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,
        0,0,0,0,hwnd,reinterpret_cast<HMENU>(kNicknameControl),instance,nullptr);
    save_control=CreateWindowExW(0,L"BUTTON",T(L"保存"),WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON|BS_NOTIFY,
        0,0,0,0,hwnd,reinterpret_cast<HMENU>(kSaveControl),instance,nullptr);
    if(!fullscreen_control||!nickname_control||!save_control)throw std::runtime_error("Cannot create quick settings");
    SetWindowSubclass(nickname_control,NicknameProc,1,reinterpret_cast<DWORD_PTR>(this));
    SendMessageW(nickname_control,EM_SETLIMITTEXT,64,0);
    PositionPreferences();ReloadPreferences();
  }
  void PositionPreferences(UINT dpi=0) {
    if(!nickname_control)return;
    if(!dpi)dpi=GetDpiForWindow(hwnd);const auto scale=float(dpi)/96;
    const auto face=LauncherFont(language).family().toStdWString();
    const auto font=CreateFontW(-MulDiv(13,int(dpi),96),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,face.c_str());
    for(const auto pair:std::array{std::pair{fullscreen_control,layout.fullscreen()},
                                  std::pair{nickname_control,layout.nickname()},std::pair{save_control,layout.save()}}) {
      const auto r=pair.second;
      if(font)SendMessageW(pair.first,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
      int left=int(r.left*scale),top=int(r.top*scale),width=int(r.right*scale)-left,height=int(r.bottom*scale)-top;
      if(pair.first==nickname_control) {
        // Keep a real single-line edit (IME, selection, horizontal scrolling).
        // Center its font-height client area inside the separately drawn field.
        const auto dc=GetDC(nickname_control);
        if(!dc)throw std::runtime_error("Cannot measure nickname font");
        const auto old=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(nickname_control,WM_GETFONT,0,0)));
        TEXTMETRICW metrics{};const auto measured=GetTextMetricsW(dc,&metrics);
        SelectObject(dc,old);ReleaseDC(nickname_control,dc);
        if(!measured)throw std::runtime_error("Cannot measure nickname text height");
        const auto inset=MulDiv(6,int(dpi),96);
        const auto line=std::min(height,static_cast<int>(metrics.tmHeight));
        left+=inset;width-=2*inset;top+=(height-line)/2;height=line;
        SendMessageW(nickname_control,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
      }
      if(pair.first==fullscreen_control) {
        SendMessageW(fullscreen_control,CB_SETITEMHEIGHT,WPARAM(-1),MulDiv(22,int(dpi),96));
        SendMessageW(fullscreen_control,CB_SETITEMHEIGHT,0,MulDiv(26,int(dpi),96));
        height=MulDiv(230,int(dpi),96);
      }
      SetWindowPos(pair.first,nullptr,left,top,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
    }
    if(font){if(form_font)DeleteObject(form_font);form_font=font;}
  }
  static COLORREF NativeColor(QRgb color) {return RGB(qRed(color),qGreen(color),qBlue(color));}
  void DrawDisplayChoice(const DRAWITEMSTRUCT& item) const {
    const auto& colors=renderer.Colors();
    const bool current=item.itemState&ODS_COMBOBOXEDIT;
    const bool selected=!current && (item.itemState&ODS_SELECTED);
    const bool disabled=item.itemState&ODS_DISABLED;
    const auto bg=disabled?colors.disabled:selected?colors.action:colors.card;
    const auto fg=disabled?colors.disabled_text:selected?colors.action_text:colors.text;
    const auto dc=item.hDC;
    const int saved=SaveDC(dc);
    SetDCBrushColor(dc,NativeColor(bg));
    FillRect(dc,&item.rcItem,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    // CB_GETLBTEXT reads the same localized label exposed to keyboard and accessibility clients.
    const auto length=SendMessageW(item.hwndItem,CB_GETLBTEXTLEN,item.itemID,0);
    if(length!=CB_ERR) {
      std::wstring label(size_t(length)+1,L'\0');
      SendMessageW(item.hwndItem,CB_GETLBTEXT,item.itemID,reinterpret_cast<LPARAM>(label.data()));
      auto bounds=item.rcItem;
      bounds.left+=MulDiv(5,GetDpiForWindow(item.hwndItem),96);
      SetTextColor(dc,NativeColor(fg));SetBkMode(dc,TRANSPARENT);
      DrawTextW(dc,label.data(),int(length),&bounds,DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
    }
    if(current && (item.itemState&ODS_FOCUS) && !(item.itemState&ODS_NOFOCUSRECT))
      DrawFocusRect(dc,&item.rcItem);
    RestoreDC(dc,saved);
  }
  void EnablePreferences() {
    const bool enabled=preferences_available&&!busy&&!child;
    if(preferences_available && (display_choices.size()==2)!=(SelectedArcade()!=nullptr))
      PopulateDisplay(ResolveSharedSettings(Ini::Parse(preferences_text)));
    EnableWindow(fullscreen_control,enabled);EnableWindow(nickname_control,enabled);
    EnableWindow(save_control,enabled&&preferences_dirty);
  }
  void PopulateDisplay(const Settings& settings) {
    const DisplaySelection current{settings.fullscreen,settings.window_width,settings.window_height};
    const auto* arcade=SelectedArcade();
    display_choices=GameDisplayChoices(current,arcade!=nullptr);
    const auto selected=std::ranges::find(display_choices,current)-display_choices.begin();
    SendMessageW(fullscreen_control,CB_RESETCONTENT,0,0);
    for(const auto& choice:display_choices) {
      const auto label=arcade&&!choice.fullscreen?std::wstring(T(L"窗口模式")):DisplayLabel(choice);
      if(SendMessageW(fullscreen_control,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0)
        throw std::runtime_error("Cannot populate display choices");
    }
    SendMessageW(fullscreen_control,CB_SETCURSEL,WPARAM(selected),0);
  }
  std::optional<DisplaySelection> CurrentDisplay() const {
    const auto index=SendMessageW(fullscreen_control,CB_GETCURSEL,0,0);
    if(index<0 || size_t(index)>=display_choices.size())return {};
    return display_choices[size_t(index)];
  }
  DisplaySelection SelectedDisplay() const {
    const auto current=CurrentDisplay();
    if(!current)throw std::runtime_error("Choose a display mode");
    return *current;
  }
  void DisplayChanged() {
    if(loading_preferences || !preferences_available)return;
    const auto selection=CurrentDisplay();
    if(!selection)return;
    const auto saved=ResolveSharedSettings(Ini::Parse(preferences_text));
    if(*selection==DisplaySelection{saved.fullscreen,saved.window_width,saved.window_height})return;
    SaveSharedDisplay(options.root,preferences_text,*selection);
    display_choices.front()={true,selection->width,selection->height};
    preferences_text=Ini::ReadText(ConfigPath(options.root));
    const auto count=GetWindowTextLengthW(nickname_control);
    std::wstring name(size_t(count)+1,L'\0');GetWindowTextW(nickname_control,name.data(),int(name.size()));name.resize(count);
    preferences_dirty=Utf8(name)!=ResolveSharedSettings(Ini::Parse(preferences_text)).nickname;
    message.clear();EnablePreferences();InvalidateRect(hwnd,nullptr,FALSE);
  }
  void ReloadPreferences() {
    loading_preferences=true;
    try {
      preferences_text=Ini::ReadText(EnsureConfig(options.root));
      const auto ini=Ini::Parse(preferences_text);const auto settings=ResolveSharedSettings(ini);
      ApplyDesktopTheme(ini);
      menu_keys=settings.keyboard;
      if(menu_controller)menu_controller->SetMappings(ControllerMappings(ini));
      sdoj_external=cave::launcher::ReadSdojRecomp(ini);
      big_picture_mode=cave::launcher::ReadBigPictureMode(ini);
      language=options.language.value_or(cave::launcher::ReadLanguage(ini));
      ApplyLauncherFont(language);
      PopulateDisplay(settings);SetWindowTextW(save_control,T(L"保存"));
      SetWindowTextW(nickname_control,Wide(settings.nickname).c_str());
      preferences_available=true;preferences_dirty=false;UpdateOverrideHint(ini);
    } catch(const std::exception& error) {
      preferences_available=false;preferences_dirty=false;
      message=T(L"快捷设置读取失败，请打开配置文件修正后刷新");Log(options.root,error.what());
    }
    loading_preferences=false;EnablePreferences();InvalidateRect(hwnd,nullptr,FALSE);
  }
  void UpdateOverrideHint(const Ini& ini) {
    override_hint.clear();
    if(library.visible.empty())return;
    const auto hint=GameSettingsHint(LauncherCatalogue()[selected],ini);
    if(!hint.empty())override_hint=T(hint);
  }
  bool SavePreferences() {
    if(!preferences_dirty)return true;
    if(!preferences_available)throw std::runtime_error("Fix config.ini and refresh before saving quick settings.");
    const auto count=GetWindowTextLengthW(nickname_control);
    std::wstring name(size_t(count)+1,L'\0');GetWindowTextW(nickname_control,name.data(),int(name.size()));name.resize(count);
    const auto nickname=Utf8(name);const auto display=SelectedDisplay();
    (void)PreviewSharedPreferences(preferences_text,display,nickname);
    if(nickname!=ResolveSharedSettings(Ini::Parse(preferences_text)).nickname &&
        !ConfirmNickname(renderer,hwnd,NicknameDisplayDetails(Ini::Parse(preferences_text),nickname,options.root,language))) {
      SetFocus(nickname_control);return false;
    }
    SaveSharedPreferences(options.root,preferences_text,display,nickname);
    ReloadPreferences();message=T(L"快捷设置已保存，下次启动生效");
    Log(options.root,"shared-preferences-updated");
    return true;
  }
  void ManualRefresh() {
    if(busy||child)return;
    if(preferences_dirty && !DataNotice(T(L"刷新将放弃尚未保存的快捷设置，重新读取 config.ini。继续吗？"),true))return;
    ReloadPreferences();RefreshUpdates();Refresh();
  }
  void Select(size_t index,bool refresh_data=true) {
    if(work && (work->starting||work->copying))return;
    if(std::ranges::find(library.visible,index)==library.visible.end())return;
    const bool changed=selected!=index;
    selected=index;focus=0;SetFocus(hwnd);EnsureVisible();
    if(changed && renderer.sideView)ShowSide();
    try {UpdateOverrideHint(Ini::Parse(preferences_text));}catch(...){override_hint.clear();}
    EnablePreferences();
    // Take() consults selected when the current row finishes, including
    // controller navigation. Completed cards remain usable without a rescan.
    if(refresh_data)StartNextInspection();
    InvalidateRect(hwnd,nullptr,FALSE);
  }
  void MoveDesktopSelection(MenuKey key,bool refresh_data=true) {
    const auto position=VisiblePosition();
    if(!position)return;
    const auto next=MoveDesktopCard(layout,*position,key);
    if(next==*position)return;
    if(!refresh_data && !busy)message.clear();
    Select(library.visible[next],refresh_data);
  }
  void LaunchSelected() {
    if(close_requested || (renderer.providers.install && selected==install_card))return;
    if(busy||child||library.visible.empty()||rows[selected].inspection.state=="not_built")return;
    if(rows[selected].inspection.state=="provider_setup"){OpenGamePage(selected);return;}
    if(const auto* arcade=SelectedArcade()) {
      const auto ini=Ini::Load(ConfigPath(options.root));
      const auto data=options.data.empty()?ini.DataDirectory(arcade->game):options.data;
      rows[selected].inspection=cave::launcher::InspectArcadeRecomp(*arcade,options.root,data);
      if(ArcadeNeedsSetup(rows[selected].inspection)){ShowArcadeSetup();return;}
    } else if(ExternalSelected()) {
      if(!fs::is_regular_file(cave::launcher::SdojRecompExecutable(options.root))) {ShowSdojSetup();return;}
    } else if(!CanPlay(rows[selected].inspection))return;
    if(SavePreferences())Refresh(true);
  }
  const cave::launcher::ArcadeRecomp* SelectedArcade() const {return FindArcadeRecomp(LauncherCatalogue()[selected].id);}
  bool ExternalSelected() const {return sdoj_external && LauncherCatalogue()[selected].id=="sdoj";}
  std::wstring_view SelectedProjectUrl() const {
    if(BigPicture() || busy || child || library.visible.empty())return {};
    return CardProject(LauncherCatalogue()[selected],rows[selected],sdoj_external);
  }
  void ShowArcadeSetup() {
    const auto& arcade=*SelectedArcade();
    const auto& data=rows[selected].inspection;
    const bool install=data.state=="arcade_program_missing";
    std::wstring content;
    if(install) {
      content=T(L"从官方发布页下载 Windows ZIP，完整解压到");
      content+=L"\n"+DataChild(options.root,arcade.game.executable).parent_path().make_preferred().native()+L"\n\n";
    }
    content+=T(arcade.rom_hint);
    content+=L"\n"+fs::path(data.data_dir).make_preferred().native();
    const TASKDIALOG_BUTTON buttons[]{{IDOK,T(L"选择 ROM…")},{IDYES,T(L"打开官方发布页")}};
    TASKDIALOGCONFIG dialog{};dialog.cbSize=sizeof(dialog);dialog.hwndParent=hwnd;
    dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
    dialog.pszWindowTitle=kWindowTitle;dialog.pszMainInstruction=T(arcade.setup_title);
    dialog.pszContent=content.c_str();dialog.dwCommonButtons=TDCBF_CLOSE_BUTTON;
    dialog.cButtons=install?2:1;dialog.pButtons=buttons;dialog.nDefaultButton=IDCLOSE;
    int choice{};
    Check(launcherPrompt(renderer,dialog,choice),"Show DonPachi Recomp setup");
    if(choice==IDYES)OpenPath(hwnd,std::wstring(arcade.project)+L"/releases/latest");
    if(choice==IDOK)Choose();
    InvalidateRect(hwnd,nullptr,FALSE);
  }
  void ShowSdojSetup() {
    const auto directory=(options.root/cave::launcher::kSdojRecompDirectory).make_preferred().native();
    const auto content=std::wstring(T(L"从 eandis 的官方发布页下载 Windows x64 ZIP，然后完整解压到："))+
        L"\n\n"+directory+L"\n\nDoDonPachi SaiDaiOuJou.exe";
    TASKDIALOGCONFIG dialog{};dialog.cbSize=sizeof(dialog);
    dialog.hwndParent=hwnd;dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
    dialog.pszWindowTitle=kWindowTitle;dialog.pszMainInstruction=T(L"安装 SDOJ-Recomp");
    dialog.pszContent=content.c_str();dialog.dwCommonButtons=TDCBF_CLOSE_BUTTON;
    const TASKDIALOG_BUTTON buttons[]{{IDYES,T(L"打开官方发布页")}};
    dialog.cButtons=UINT(std::size(buttons));dialog.pButtons=buttons;dialog.nDefaultButton=IDCLOSE;
    int choice{};
    Check(launcherPrompt(renderer,dialog,choice),"Show SDOJ-Recomp setup");
    if(choice==IDYES)OpenPath(hwnd,cave::launcher::kSdojRecompRelease);
  }
  size_t install_card{};
  std::wstring providerFailure;
  ULONGLONG providerFailureUntil{};
  void RestoreLayout() {
    const auto r=renderer.LoadLayout(options.root);
    if(r.width()<320 || r.height()<240 || r.width()>32768 || r.height()>32768 ||
       r.left()<-100000 || r.left()>100000 || r.top()<-100000 || r.top()>100000)return;
    const auto b=FitToWorkArea({r.left(),r.top(),r.right()+1,r.bottom()+1});
    SetWindowPos(hwnd,nullptr,b.left,b.top,b.right-b.left,b.bottom-b.top,SWP_NOZORDER|SWP_NOACTIVATE);
  }
  void SaveLayout() {
    if(restoredBackup)return;
    if(BigPicture())return;
    WINDOWPLACEMENT placement{sizeof(placement)};
    if(!GetWindowPlacement(hwnd,&placement))return;
    RECT bounds=placement.rcNormalPosition;
    if(!IsIconic(hwnd) && !IsZoomed(hwnd))GetWindowRect(hwnd,&bounds);
    else {
      MONITORINFO mi{sizeof(mi)};
      if(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi))
        OffsetRect(&bounds,mi.rcWork.left-mi.rcMonitor.left,mi.rcWork.top-mi.rcMonitor.top);
    }
    renderer.SaveLayout(options.root,QRect(bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top),
                        IsZoomed(hwnd) || (IsIconic(hwnd) && (placement.flags&WPF_RESTORETOMAXIMIZED)));
  }
  void ToggleSide() {
    if(renderer.sideView){renderer.CloseSide();return;}
    if(!busy && !child)ShowSide();
  }
  void ShowSide() {
    if(library.visible.empty() || BigPicture() || renderer.pageView)return;
    const auto index=selected;
    renderer.GamePage(nullptr,reinterpret_cast<quintptr>(hwnd),index,rows[index],sdoj_external,false,options.root,
        [this,index](VersionAction action){
          try {ApplyVersion(index,action);}
          catch(const std::exception& error){Log(options.root,error.what());Error(hwnd,error.what(),&renderer);}
        });
  }
  void OpenGamePage(size_t index,ExternalControl entry=ExternalControl::Details) {
    if(busy||child)return;
    if(renderer.pageView)return;
    renderer.CloseSide();
    // Native siblings can paint over the embedded Qt view during WM_SIZE.
    const auto controls=std::array{nickname_control,save_control};
    if(!BigPicture())for(auto control:controls)ShowWindow(control,SW_HIDE);
    const auto restore=qScopeGuard([&]{
      if(!BigPicture())for(auto control:controls)ShowWindow(control,SW_SHOWNA);
    });
    const auto result=renderer.GamePage(nullptr,reinterpret_cast<quintptr>(hwnd),index,rows[index],sdoj_external,BigPicture(),options.root,{},entry);
    if(menu_controller)menu_controller->Reset();
    InvalidateRect(hwnd,nullptr,FALSE);
    if(result)ApplyVersion(index,*result);
  }
  void ApplyVersion(size_t index,const VersionAction& action) {
    if(child || busy || renderer.providers.install || (renderer.pageView && !action.install))return;
    const auto& game=LauncherCatalogue()[index];
    if(action.install) {
      renderer.providers.Install(options.root,*action.provider);
      install_card=index;
      renderer.RefreshVersions();
      message=T(L"正在安装…");
      InvalidateRect(hwnd,nullptr,FALSE);
      return;
    }
    if(action.checked)return;
    if(game.id!="sdoj") {
      const IniEdit edit{"game."+std::string(game.id),kProviderKey,action.provider?action.provider->id:"",!action.provider};
      UpdateConfig(options.root,Ini::ReadText(EnsureConfig(options.root)),{&edit,1});
      preferences_text=Ini::ReadText(ConfigPath(options.root));
      rows[index].provider=action.provider;
      rows[index].configuredProvider=action.provider!=nullptr;
      RefreshCard(index);
      message.clear();
      return;
    }
    const auto before=Ini::ReadText(EnsureConfig(options.root));
    const std::array changes{IniEdit{"game.sdoj","eandis",sdoj_external?"false":"true"}};
    UpdateConfig(options.root,before,changes);
    preferences_text=Ini::ReadText(ConfigPath(options.root));
    sdoj_external=!sdoj_external;
    message.clear();InvalidateRect(hwnd,nullptr,FALSE);
  }
  void SelectLanguage(size_t index) {
    if(busy||child||!preferences_available)return;
    const auto next=kLanguageChoices.at(index);if(next==language)return;
    const std::array changes{IniEdit{"collection","language",cave::launcher::LanguageCode(next)}};
    UpdateConfig(options.root,preferences_text,changes);
    preferences_text=Ini::ReadText(ConfigPath(options.root));
    language=next;options.language.reset();
    ApplyLauncherFont(language);
    PositionPreferences();
    PopulateDisplay(ResolveSharedSettings(Ini::Parse(preferences_text)));SetWindowTextW(save_control,T(L"保存"));
    UpdateOverrideHint(Ini::Parse(preferences_text));message.clear();
    if(renderer.sideView)ShowSide();
    InvalidateRect(hwnd,nullptr,FALSE);
  }
  bool BigPicture() const { return desktop_window.has_value(); }
  BigPictureLayout BigView() const {
    return {layout.width,layout.height,library.visible.size(),VisiblePosition().value_or(0),big_picture_mode};
  }
  void FitBigPicture() {
    MONITORINFO monitor{};
    monitor.cbSize=sizeof(monitor);
    if(!GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor))return;
    const auto area=monitor.rcMonitor;
    SetWindowPos(hwnd,HWND_TOP,area.left,area.top,area.right-area.left,area.bottom-area.top,
                 SWP_NOACTIVATE|SWP_FRAMECHANGED);
  }
  void SetBigPicture(bool enabled,bool startup=false) {
    const auto style=GetWindowLongPtrW(hwnd,GWL_STYLE);
    if(BigPicture()==enabled || child || (work && (work->starting || work->copying)))return;
    if(enabled){
      if(!startup)SaveLayout();
      renderer.CloseSide();
    }
    menu_open=false;
    if(enabled) {
      WINDOWPLACEMENT old{};
      old.length=sizeof(old);
      if(!GetWindowPlacement(hwnd,&old))return;
      SendMessageW(fullscreen_control,CB_SHOWDROPDOWN,FALSE,0);
      CancelPointerPress();
      if(IsZoomed(hwnd))ShowWindow(hwnd,SW_RESTORE);
      desktop_window=old;
      desktop_style=style & ~(WS_MINIMIZE|WS_MAXIMIZE);
      SetWindowLongPtrW(hwnd,GWL_STYLE,WS_POPUP|WS_CLIPCHILDREN|(style&WS_VISIBLE));
      FitBigPicture();
    } else {
      const auto placement=*std::exchange(desktop_window,std::nullopt);
      SetWindowLongPtrW(hwnd,GWL_STYLE,desktop_style|WS_VISIBLE);
      SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOMOVE|SWP_NOSIZE|SWP_FRAMECHANGED);
      SetWindowPlacement(hwnd,&placement);
      if(renderer.reopenSide)ShowSide();
    }
    for(auto control:{nickname_control,save_control})
      ShowWindow(control,enabled?SW_HIDE:SW_SHOWNA);
    if(menu_controller)menu_controller->Reset();
    focus=0;
    SetFocus(hwnd);
    EnsureVisible();
  }
  void ChooseBigPictureGame(size_t position) {
    if(position>=library.visible.size() || child || (work && (work->starting || work->copying)))return;
    if(selected==library.visible[position])return;
    if(!busy)message.clear();
    Select(library.visible[position],false);
  }
  void BigPictureAction(MenuKey key) {
    if(key==MenuKey::None || child || close_requested || (work && (work->starting || work->copying)))return;
    if(menu_open) {
      switch(key) {
        case MenuKey::Up: case MenuKey::Left: menu_selection=0;break;
        case MenuKey::Down: case MenuKey::Right: menu_selection=1;break;
        case MenuKey::Back: menu_open=false;break;
        case MenuKey::Confirm:
          if(menu_selection==0)SetBigPicture(false);
          else PostMessageW(hwnd,WM_CLOSE,0,0);
          break;
        default: break;
      }
      InvalidateRect(hwnd,nullptr,FALSE);
    } else if(key==MenuKey::Details) {
      if(VisiblePosition())OpenGamePage(selected);
    } else if(key==MenuKey::Back) {
      menu_open=true;
      menu_selection=0;
      InvalidateRect(hwnd,nullptr,FALSE);
    } else if(key==MenuKey::Confirm) {
      LaunchSelected();
    } else {
      ChooseBigPictureGame(BigView().Move(key));
    }
  }
  void StartMenuController() {
    if(!SetTimer(hwnd,kMenuControllerTimer,kMenuPollInterval,nullptr)) {
      Log(options.root,"Cannot start launcher controller timer");
      return;
    }
    try {
      menu_controller=std::make_unique<cave::launcher::MenuController>();
      menu_controller->SetMappings(ControllerMappings(Ini::Parse(preferences_text)));
    } catch(const std::exception& error) {
      Log(options.root,"launcher-controller: "+std::string(error.what()));
    }
  }
  void MenuControllerTick() {
    if(child) {GameExitTick();return;}
    for(auto& key:exit_keys_awaiting_release)if(key && !KeyHeld(key))key=0;
    if(!menu_controller)return;
    if(renderer.pageView && renderer.pageView->objectName()=="preferences")return;
    if(close_requested || (work && (work->starting || work->copying)) ||
       GetForegroundWindow()!=hwnd || !IsWindowEnabled(hwnd) || GetCapture() ||
       (!BigPicture() && SendMessageW(fullscreen_control,CB_GETDROPPEDSTATE,0,0))) {
      menu_controller->Reset();
      return;
    }
    const auto key=menu_controller->Poll();
    if(key==MenuKey::None)return;
    if(renderer.pageView)renderer.PageInput(key);
    else if(BigPicture())BigPictureAction(key);
    else if(key==MenuKey::Details)return;
    else if(key==MenuKey::Confirm)LaunchSelected();
    else MoveDesktopSelection(key,false);
  }
  void BigPictureKeyboard(WPARAM key, bool repeated) {
    if(key && std::ranges::find(exit_keys_awaiting_release,key)!=exit_keys_awaiting_release.end())return;
    const auto action=BigPictureKey(menu_keys,unsigned(key));
    if(action!=MenuKey::None) {
      if(!repeated || (action!=MenuKey::Confirm && action!=MenuKey::Back && action!=MenuKey::Details))BigPictureAction(action);
      return;
    }
    switch(key) {
      case VK_HOME:ChooseBigPictureGame(0);break;
      case VK_END:if(!library.visible.empty())ChooseBigPictureGame(library.visible.size()-1);break;
      case VK_F5:ManualRefresh();break;
      case VK_F11:if(!repeated)SetBigPicture(false);break;
    }
  }
  void BigPictureClick(float x,float y) {
    if(child || (work && (work->starting || work->copying)))return;
    const auto view=BigView();
    if(menu_open) {
      for(size_t item=0;item<2;++item) {
        if(!Inside(view.MenuItem(item),x,y))continue;
        menu_selection=item;
        BigPictureAction(MenuKey::Confirm);
        break;
      }
    } else if(Inside(view.DesktopButton(),x,y)) {
      SetBigPicture(false);
    } else {
      for(size_t position=view.First();position<view.Last();++position) {
        if(!Inside(view.Card(position),x,y))continue;
        if(position==view.selected)LaunchSelected();
        else ChooseBigPictureGame(position);
        break;
      }
    }
  }
  bool Input(MSG& input) {
    if(BigPicture() || renderer.pageView)return false;
    if(input.message!=WM_KEYDOWN || (input.hwnd!=hwnd && !IsChild(hwnd,input.hwnd)))return false;
    try {
      if(card_press || external_pressed.control!=ExternalControl::None) {if(input.wParam==VK_ESCAPE)CancelPointerPress();return true;}
      if(input.wParam==VK_TAB) {
        const auto current=GetFocus();
        const auto actions=FooterActions(library.visible.empty()?nullptr:&LauncherCatalogue()[selected],
                                         rows[selected].inspection,sdoj_external,busy||child);
        int slot=current==fullscreen_control?1:(current==nickname_control?2:(current==save_control?3:focus));
        constexpr int slots=kThemeFocus+1;
        for(int step=0;step<slots;++step) {
          slot=(slot+((GetKeyState(VK_SHIFT)&0x8000)?slots-1:1))%slots;
          const auto control=slot==1?fullscreen_control:(slot==2?nickname_control:(slot==3?save_control:hwnd));
          if(!IsWindowEnabled(control))continue;
          if(!actions.AllowsFocus(slot))continue;
          if(slot>=10 && (busy||child||!preferences_available))continue;
          if(slot==15 && !UpdateVisible())continue;
          if(slot==kProjectLinkFocus && SelectedProjectUrl().empty())continue;
          focus=slot;SetFocus(control);InvalidateRect(hwnd,nullptr,FALSE);break;
        }
        return true;
      }
      if(input.hwnd==nickname_control && input.wParam==VK_RETURN) {
        if(SavePreferences()) {SetFocus(hwnd);focus=0;InvalidateRect(hwnd,nullptr,FALSE);}return true;
      }
      if(input.hwnd==save_control && input.wParam==VK_RETURN) {if(SavePreferences())InvalidateRect(hwnd,nullptr,FALSE);return true;}
      if(input.hwnd!=hwnd && input.wParam==VK_F11) {
        SendMessageW(hwnd,input.message,input.wParam,input.lParam);
        return true;
      }
      if(input.hwnd!=hwnd && input.wParam==VK_F5) {ManualRefresh();return true;}
    }catch(const std::exception& error){Log(options.root,error.what());Error(hwnd,error.what(),&renderer);return true;}
    return false;
  }
  void StartNextInspection() {
    if(!hwnd || busy || child || close_requested || scanWorker.joinable())return;
    const auto index=scanQueue.Take(selected);
    if(!index)return;
    if(!scan)scan=std::make_shared<LibraryScan>(options.root);
    scanResult=std::make_shared<Row>();
    scanWorker=std::thread([batch=scan,index=*index,result=scanResult,window=hwnd,root=options.root] {
      SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
      *result=batch->Read(index);
      if(result->inspection.state=="missing_runtime") {
        try {cave::launcher::reports::RecordRuntimeFailure(root,LauncherCatalogue()[index].id);} catch(...) {}
      }
      PostMessageW(window,kInspectionDone,0,0);
    });
  }
  void InspectionDone() {
    if(!scanWorker.joinable())return;
    scanWorker.join();
    if(const auto index=scanQueue.Finish()) {
      rows[*index]=std::move(*scanResult);
      if(*index==selected)renderer.UpdateSideStatus(rows[*index].inspection);
    }
    scanResult.reset();
    InvalidateRect(hwnd,nullptr,FALSE);
    StartNextInspection();
  }
  void RefreshCard(size_t index) {
    scan.reset();
    scanQueue.RefreshOne(index);
    rows[index].inspection.state="checking";
    StartNextInspection();
    InvalidateRect(hwnd,nullptr,FALSE);
  }
  void Refresh(bool launch=false,const fs::path& copy_source={}) {
    if (busy || child) return;
    if(!launch && copy_source.empty()) {
      scan.reset();
      scanQueue.RefreshAll();
      StartNextInspection();
      return;
    }
    if (worker.joinable()) worker.join();
    busy=true;EnablePreferences();work=std::make_shared<Work>();work->starting=launch;
    work->copying=!copy_source.empty();
    const auto* provider=rows[selected].provider;
    work->external=launch&&(provider||ExternalSelected()||SelectedArcade());
    work->selected=selected;
    if (work->external) {
      // Acquire on the UI thread, which also releases the Windows mutex after the game exits.
      try { external_session.emplace(options.root); }
      catch (const std::exception& error) { work->error=error.what();Complete();return; }
    }
    const auto task=work;const auto root=options.root;const auto id=std::string(LauncherCatalogue()[selected].id);const auto profile=options.profile;
    const auto window=hwnd;const auto data=options.data;
    worker=std::thread([task,root,id,profile,window,data,copy_source,provider] {
      try {
        const auto progress=[task,window](uint64_t done,uint64_t total){
          task->copied=done;task->total=total;if(task->alive)PostMessageW(window,kCopyProgress,0,0);
        };
        const auto cancelled=[task]{return task->cancelled.load();};
        if(task->copying)task->copy_result=CopyDataToCollection(root,FindGame(id),copy_source,progress,cancelled);
        if (task->starting) {
          const auto ini=Ini::Load(ConfigPath(root));
          if(provider)task->launch=PrepareNativeWindows(*provider,root,ini,profile,data);
          else if(const auto* arcade=FindArcadeRecomp(id)) {
            task->launch=cave::launcher::PrepareArcadeRecomp(*arcade,root,ini,profile,data);
            task->arcade_fullscreen=ResolveSharedSettings(ini).fullscreen;
          }
          else if(task->external)task->launch=cave::launcher::PrepareSdojRecomp(root,ini,data,GetDpiForSystem(),profile,SdojFullscreenMode());
          else task->launch=PrepareLaunch(FindGame(id),root,ini,LaunchProfile(root,ini,FindGame(id),profile,data),data);
          auto shortcuts=ReadGameExitShortcuts(ini,root,id);
          if(shortcuts.keyboard[0] || !shortcuts.buttons.empty() || !shortcuts.controller_bindings.empty())
            task->game_exit_shortcuts=std::move(shortcuts);
          Log(root,"launch-verification "+task->launch->verification);
          if(id=="daioujou") {
            VerificationCache cache(root);
            task->arrange=daioujou::InspectArrangeMusic(task->launch->paths.data,CheckLevel::Full,&cache);
          }
        }
      } catch(const std::exception& error) {task->error=error.what();}
      if(task->alive) PostMessageW(window,kWorkDone,0,0);
    });
    InvalidateRect(hwnd,nullptr,FALSE);
  }
  void Complete() {
    if(worker.joinable())worker.join();busy=false;EnablePreferences();
    if (!work) return;
    if(close_requested){work.reset();DestroyWindow(hwnd);return;}
    const auto index=work->selected;
    if(work->arrange)rows[index].arrange=std::move(*work->arrange);
    try {
      if(!work->error.empty())throw std::runtime_error(work->error);
      if(work->launch) {
        if(work->arcade_fullscreen)cave::launcher::SetArcadeFullscreen(*work->launch,*work->arcade_fullscreen);
        child.emplace(StartGame(*work->launch,work->external?work->launch->executable.parent_path():fs::path{}));
        StartExitMonitor(std::move(work->game_exit_shortcuts));
        game_focus_pending=BigPicture();
        if(game_focus_pending && GetForegroundWindow()==hwnd)AllowSetForegroundWindow(child->pid());
        active_game=work->launch->game;
        close_shortcut=cave::launcher::reports::CloseShortcut::None;
        message=T(L"正在运行：")+Wide(FindLauncherGame(work->launch->game).DisplayName());SetTimer(hwnd,kChildTimer,250,nullptr);
        const std::string engine=!work->external?"":" engine="+(rows[index].provider?rows[index].provider->id:FindArcadeRecomp(active_game)?active_game:"eandis");
        Log(options.root,"launch game="+work->launch->game+engine+" pid="+std::to_string(child->pid()));
      } else if(work->copy_result) {
        message=T(L"数据已复制并逐文件校验，配置已更新");
        Log(options.root,"data-copy-complete files="+std::to_string(work->copy_result->files)+" bytes="+std::to_string(work->copy_result->bytes));
        if(!work->copy_result->guide_backup.empty())Log(options.root,"placement-guide-backup="+Utf8(work->copy_result->guide_backup));
      } else {message.clear();}
    }catch(const std::exception& error){
      if(!child)external_session.reset();
      message=work->copying?T(L"数据复制未完成，请查看详细信息"):T(L"无法启动，请检查数据和运行组件");
      Log(options.root,error.what());
      if(!BigPicture())Error(hwnd,error.what(),&renderer);
    }
    const bool copied=work->copying;work.reset();
    if(copied)ReloadPreferences();EnablePreferences();
    if(!child)RefreshCard(index);
    InvalidateRect(hwnd,nullptr,FALSE);
  }
  void ChildTick() {
    if(!child)return;
    if(const auto code=child->ExitCode()) {
      const bool external=bool(external_session);
      if(!external)cave::launcher::reports::RecordProcessExit(options.root,active_game,child->pid(),child->CreationTime(),*code,close_shortcut);
      const bool requested_close=!external && child->RequestedWindowClose(options.root,active_game,*code);
      const bool cleaned_up=eandis_exit_finished && *code==ERROR_CANCELLED;
      const bool failed=*code && !requested_close && !cleaned_up;
      const auto detail=T(L"游戏异常退出（退出码 ")+std::to_wstring(*code)+T(L"）。\n\n日志目录：logs/")+Wide(active_game)+T(L"/\n启动器可以继续使用。");
      Log(options.root,"child-exit code="+std::to_string(*code));
      if(failed && FindArcadeRecomp(active_game))message=T(L"游戏异常退出，请查看外部程序安装目录内的日志");
      else message=failed?(external && active_game=="sdoj"?T(L"SDOJ-Recomp 已退出，请查看其目录内的日志"):T(L"游戏异常退出，请查看该游戏的日志")):L"";
      if(game_exit_shortcuts) {
        std::ranges::transform(game_exit_shortcuts->keyboard,exit_keys_awaiting_release.begin(),
            [](std::uint16_t key){return KeyHeld(key)?key:0;});
        SetGameExitKeyboard(false);
        game_exit_shortcuts.reset();
        ResetGameExit();
      }
      child.reset();external_session.reset();active_game.clear();game_focus_pending=false;KillTimer(hwnd,kChildTimer);
      eandis_exit_requested=eandis_exit_finished=false;
      eandis_quiet_since=0;
      StartNextInspection();
      if(menu_controller)menu_controller->Reset();
      ShowWindow(hwnd,SW_SHOWNORMAL);SetForegroundWindow(hwnd);EnablePreferences();InvalidateRect(hwnd,nullptr,FALSE);
      if(!external && !BigPicture() && failed)OpenSettings(QString::fromStdWString(detail));
    } else if(eandis_exit_requested && !eandis_exit_finished) {
      FinishEandisExit(GetTickCount64());
    } else if(game_focus_pending) {
      // Leave the launcher behind the game so Windows can return focus when the game closes.
      if(const auto game=VisibleGameWindow(child->pid());game)
        game_focus_pending=GetForegroundWindow()==hwnd && !SetForegroundWindow(game);
    }
  }
  // Use the same scale and palette as the embedded settings panel.
  int SettingsDialog(QDialog& dialog) {
    if(renderer.pageView) {
      dialog.setParent(renderer.pageView,Qt::Dialog|Qt::FramelessWindowHint);
      dialog.setFont(LauncherFont(language));
      dialog.setStyleSheet(renderer.SettingsStyle());
      dialog.setAttribute(Qt::WA_QuitOnClose,false);
      return dialog.exec();
    }
    auto host=std::unique_ptr<QWindow>(QWindow::fromWinId(WId(hwnd)));
    if(!host)return QDialog::Rejected;
    dialog.setFont(LauncherFont(language));
    dialog.setStyleSheet(renderer.SettingsStyle());
    dialog.setWindowFlag(Qt::FramelessWindowHint);
    dialog.setAttribute(Qt::WA_QuitOnClose,false);
    dialog.winId();
    dialog.windowHandle()->setTransientParent(host.get());
    dialog.resize(dialog.sizeHint().boundedTo(host->size()));
    dialog.move(host->mapToGlobal(QPoint((host->width()-dialog.width())/2,(host->height()-dialog.height())/2)));
    EnableWindow(hwnd,FALSE);
    auto restore=qScopeGuard([&]{if(IsWindow(hwnd)){EnableWindow(hwnd,TRUE);SetForegroundWindow(hwnd);}});
    return dialog.exec();
  }
  bool DataNotice(std::wstring_view text,bool confirm=false) {
    QDialog prompt;
    prompt.setObjectName("preferences");
    auto* column=new QVBoxLayout(&prompt);
    column->setContentsMargins(22,20,22,20);
    auto* body=new QLabel(QString::fromWCharArray(text.data(),qsizetype(text.size())));
    body->setTextFormat(Qt::PlainText);body->setWordWrap(true);body->setFixedWidth(410);
    column->addWidget(body);
    auto* buttons=new QHBoxLayout;
    column->addLayout(buttons);buttons->addStretch();
    if(confirm) {
      auto* cancel=new QPushButton(QString::fromWCharArray(T(L"取消")));
      buttons->addWidget(cancel);cancel->setDefault(true);
      QObject::connect(cancel,&QPushButton::clicked,&prompt,&QDialog::reject);
    }
    auto* ok=new QPushButton(DialogText(language,"确定","OK","決定","확인"));
    ok->setObjectName("primary");
    buttons->addWidget(ok);
    QObject::connect(ok,&QPushButton::clicked,&prompt,&QDialog::accept);
    return SettingsDialog(prompt)==QDialog::Accepted;
  }
  void Choose(bool copy=false,bool disc_file=false,bool save_file=false) {
    if(busy||child||LauncherCatalogue()[selected].coming_soon)return;
    const auto* arcade=SelectedArcade();
    QStringList patterns;
    if(arcade)patterns<<(arcade->game.id=="donpachi"?QString::fromStdWString(Wide(arcade->rom)):"*.zip");
    if(save_file)patterns<<"*.psu";
    if(disc_file)patterns<<"*.iso"<<"*.chd";
    const auto title=T(arcade?L"选择 ROM…":save_file?L"导入记忆卡存档…":disc_file?L"选择光盘镜像…":
                       copy?L"选择要复制到合集的游戏原始数据目录":L"选择游戏数据目录");
    FilePicker dialog(nullptr,language,renderer.SettingsStyle(),QString::fromWCharArray(title),
                      patterns.empty()?FilePicker::Folder:FilePicker::File,QString::fromStdWString(options.root.native()),patterns);
    if(SettingsDialog(dialog)!=QDialog::Accepted || dialog.selectedFiles().empty())return;
    fs::path path(dialog.selectedFiles().front().toStdWString());
    if(save_file) {
      const auto& game=LauncherCatalogue()[selected];
      if(!DataNotice(T(L"导入到当前玩家的记忆卡？同名存档会先备份。"),true))return;
      const auto data=Ini::Load(ConfigPath(options.root)).DataDirectory(game);
      const auto backup=ImportPs2Save(Paths(options.root,game.id,data,options.profile),game.id,path);
      std::wstring resultText=T(L"已导入记忆卡存档。");
      if(!backup.empty())resultText+=std::wstring(L"\n\n")+T(L"旧档备份")+L"\n"+backup.native();
      DataNotice(resultText);
      return;
    }
    if(arcade) {
      if(!IsArcadeRomFile(arcade->game.id,path)) {
        DataNotice(T(arcade->rom_hint));
        return;
      }
    }
    if(copy) {
      const auto& game=LauncherCatalogue()[selected];
      const auto target=DataChild(options.root,game.data_dir);
      const auto prompt=T(L"将完整复制并校验游戏数据。\n\n来源：")+path.native()+T(L"\n目标：")+target.native()+
          (PreservesXArrangeOnImport(game.id)?T(L"\n\n导入会保留目标中的放置说明和 X Arrange 曲包。\n继续吗？"):
          T(L"\n\n源文件保持不变。目标须为空或只含放置说明；已有游戏数据不会被覆盖。\n继续吗？"));
      if(!DataNotice(prompt,true))return;
      if(!SavePreferences())return;message=T(L"正在校验源数据…");Refresh(false,path);return;
    }
    if(!SavePreferences())return;
    SetDataDirectory(options.root,LauncherCatalogue()[selected],path);
    ReloadPreferences();Log(options.root,"data-directory-updated game="+std::string(LauncherCatalogue()[selected].id));RefreshCard(selected);
  }
  void DataMenu(QWidget* anchor) {
    if(busy||child||library.visible.empty()||LauncherCatalogue()[selected].coming_soon)return;
    if(SelectedArcade()) {
      if(ArcadeNeedsSetup(rows[selected].inspection))ShowArcadeSetup();
      else Choose();
      return;
    }
    QMenu menu(anchor);
    menu.setWindowFlag(Qt::NoDropShadowWindowHint);
    menu.setFont(LauncherFont(language));
    menu.setStyleSheet(renderer.SettingsStyle());
    auto add=[&](int id,const wchar_t* key){
      auto* action=menu.addAction(QString::fromWCharArray(T(key)));
      action->setData(id);return action;
    };
    const auto& game=LauncherCatalogue()[selected];
    if(game.backend=="ps2")add(3,L"选择光盘镜像…");
    add(1,L"选择数据目录…");
    add(2,L"复制到合集…")->setEnabled(game.integrated);
    if(game.backend=="ps2"){menu.addSeparator();add(4,L"导入记忆卡存档…");}
    auto* picked=menu.exec(anchor->mapToGlobal(QPoint(0,anchor->height())));
    const int selection=picked?picked->data().toInt():0;
    if(selection)Choose(selection==2,selection==3,selection==4);
  }
  std::optional<size_t> VisiblePosition() const {
    const auto found=std::ranges::find(library.visible,selected);
    if(found==library.visible.end())return {};
    return size_t(found-library.visible.begin());
  }
  std::optional<size_t> GameAt(float x,float y) const {
    if(y<layout.header() || y>=layout.footer())return {};
    for(size_t position=0;position<library.visible.size();++position)
      if(Inside(layout.card(position),x,y))return library.visible[position];
    return {};
  }
  ExternalHit ExternalControlAt(float x,float y) const {
    if(BigPicture())return {};
    const auto selected_project=SelectedProjectUrl();
    if(!selected_project.empty() && Inside(layout.project_link(selected_project),x,y))
      return {ExternalControl::ProjectLink,selected_project};
    if(y<layout.header() || y>=layout.footer())return {};
    for(size_t position=0;position<library.visible.size();++position) {
      const auto index=library.visible[position];
      auto hit=CardControlAt(index,rows[index],sdoj_external,layout.card(position),x,y);
      if(hit.control!=ExternalControl::None)return hit;
    }
    return {};
  }
  std::optional<size_t> DropGameAt(float x,float y) const {
    if(const auto position=layout.drop_position(x,y))return library.visible.at(*position);
    return {};
  }
  std::optional<CardDrag> DragPreview() const {
    if(!card_press || !card_press->dragged)return {};
    const auto& press=*card_press;
    const auto scale=float(GetDpiForWindow(hwnd))/96;
    const auto x=press.current.x/scale,y=press.current.y/scale;
    const auto source=std::ranges::find(library.visible,press.game);
    if(source==library.visible.end())return {};
    const auto bounds=layout.card(size_t(source-library.visible.begin()));
    const auto left=x-press.grab.x,top=y-press.grab.y;
    CardDrag preview{press.game,{left,top,left+bounds.right-bounds.left,top+bounds.bottom-bounds.top},{}};
    if(const auto game=DropGameAt(x,y);game && *game!=press.game) {
      const auto target=std::ranges::find(library.visible,*game);
      const auto rectangle=layout.card(size_t(target-library.visible.begin()));
      const bool after=target>source;
      const auto edge=after?rectangle.right+6:rectangle.left-6;
      preview.insertion=ViewRect{edge-2,rectangle.top+8,edge+2,rectangle.bottom-8};
    }
    return preview;
  }
  void CancelPointerPress() {
    if(!thumb_grab && !card_press && external_pressed.control==ExternalControl::None)return;
    thumb_grab.reset();scroll_hover=false;
    ignore_card_release=true;card_press.reset();hover=-1;
    external_pressed={};
    if(GetCapture()==hwnd)ReleaseCapture();
    InvalidateGameList();
  }
  void RefreshLibraryView() {
    layout.game_count=library.visible.size();
    hover=-1;
    if(library.visible.empty())override_hint.clear();
    if(!VisiblePosition() && !library.visible.empty())Select(library.visible.front());
    else EnsureVisible();
    InvalidateRect(hwnd,nullptr,FALSE);
  }
  void SaveLibrary(cave::launcher::GameLibrary next,bool order_changed) {
    const auto& indexes=order_changed?next.order:next.hidden;
    const std::array edits{IniEdit{"collection",order_changed?"game_order":"hidden_games",
                                  cave::launcher::GameLibrary::Encode(indexes),indexes.empty()}};
    const auto before=Ini::ReadText(EnsureConfig(options.root));
    UpdateConfig(options.root,before,edits);
    preferences_text=Ini::ReadText(ConfigPath(options.root));
    library=std::move(next);
    RefreshLibraryView();
  }
  void MoveGame(size_t from,size_t to) {
    if(busy || child || from==to)return;
    auto next=library;
    next.Move(from,to);
    SaveLibrary(std::move(next),true);
  }
  void ToggleGameHidden(size_t index) {
    if(busy || child)return;
    auto next=library;
    next.SetHidden(index,!next.Hidden(index));
    SaveLibrary(std::move(next),false);
  }
  void ToggleHiddenGames() {
    if(busy || child)return;
    library.show_hidden=!library.show_hidden;
    library.Rebuild();
    RefreshLibraryView();
  }
  void GameContextMenu(POINT screen) {
    if(busy || child)return;
    std::optional<size_t> game;
    if(screen.x==-1 && screen.y==-1) {
      const auto position=VisiblePosition();
      if(!position)return;
      game=selected;
      const auto rectangle=layout.card(*position);
      const auto scale=float(GetDpiForWindow(hwnd))/96;
      screen={LONG(rectangle.left*scale),LONG(rectangle.top*scale)};
      ClientToScreen(hwnd,&screen);
    } else {
      auto client=screen;
      ScreenToClient(hwnd,&client);
      const auto scale=float(GetDpiForWindow(hwnd))/96;
      game=GameAt(client.x/scale,client.y/scale);
    }
    if(!game)return;
    QMenu menu;
    menu.setStyleSheet(renderer.SettingsStyle());
    menu.setFont(LauncherFont(language));
    menu.setWindowFlag(Qt::NoDropShadowWindowHint);
    auto add=[](QMenu& target,int id,const wchar_t* title){
      auto* item=target.addAction(QString::fromWCharArray(title));
      item->setData(id);
      return item;
    };
    add(menu,2,T(L"游戏数据详情"))->setEnabled(!LauncherCatalogue()[*game].coming_soon);
    if(LauncherCatalogue()[*game].id=="sdoj" && preferences_available) {
      const auto backend=SdojInputBackend(Ini::Parse(preferences_text));
      auto* input=menu.addMenu(QString::fromWCharArray(T(L"eandis 手柄输入")));
      add(*input,3,T(L"自动"));add(*input,4,L"XInput");add(*input,5,L"SDL");
      for(auto* action:input->actions()) {
        action->setCheckable(true);
        action->setChecked(action->data().toInt()==(backend=="xinput"?4:backend=="sdl"?5:3));
      }
    }
    add(menu,6,T(L"游戏详情"));
    add(menu,1,T(library.Hidden(*game)?L"取消隐藏":L"隐藏游戏"));
    auto host=std::unique_ptr<QWindow>(QWindow::fromWinId(WId(hwnd)));
    ScreenToClient(hwnd,&screen);
    const auto scale=GetDpiForWindow(hwnd)/96.f;
    auto* chosen=menu.exec(host?host->mapToGlobal(QPoint(qRound(screen.x/scale),qRound(screen.y/scale))):QCursor::pos());
    const int action=chosen?chosen->data().toInt():0;
    if(action==6)OpenGamePage(*game);
    else if(action==1)ToggleGameHidden(*game);
    else if(action==2)ShowDetails(*game);
    else if(action>=3 && action<=5 && SavePreferences()) {
      const std::array edits{IniEdit{"game.sdoj","eandis_input_backend",action==4?"xinput":"sdl",action==3}};
      UpdateConfig(options.root,preferences_text,edits);
      ReloadPreferences();
    }
  }
  void ApplyDesktopTheme(const Ini& ini) {
    renderer.SetDesktopTheme(ini);
    const BOOL dark=renderer.IsDark();
    DwmSetWindowAttribute(hwnd,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
    SetWindowTheme(hwnd,dark?L"DarkMode_Explorer":nullptr,nullptr);
    SetWindowTheme(save_control,dark?L"DarkMode_Explorer":nullptr,nullptr);
    SetWindowTheme(fullscreen_control,dark?L"DarkMode_CFD":nullptr,nullptr);
    COMBOBOXINFO combo{};combo.cbSize=sizeof(combo);
    if(GetComboBoxInfo(fullscreen_control,&combo))
      SetWindowTheme(combo.hwndList,dark?L"DarkMode_Explorer":nullptr,nullptr);
    RedrawWindow(hwnd,nullptr,nullptr,RDW_FRAME|RDW_INVALIDATE|RDW_ALLCHILDREN);
  }
  void ToggleTheme() {
    if(!preferences_available || busy || child)return;
    const std::array edits{IniEdit{"collection","theme",renderer.IsDark()?"light":"dark"}};
    UpdateConfig(options.root,Ini::ReadText(EnsureConfig(options.root)),edits);
    preferences_text=Ini::ReadText(ConfigPath(options.root));
    ApplyDesktopTheme(Ini::Parse(preferences_text));
    if(renderer.sideView)ShowSide();
  }
  void EnsureVisible() {
    if(BigPicture()){InvalidateRect(hwnd,nullptr,FALSE);return;}
    if(const auto position=VisiblePosition()) {
      const auto top=float(*position/layout.columns())*(layout.row_height()+layout.row_gap()),bottom=top+layout.row_height();
      if(top<layout.scroll)layout.scroll=top;
      if(bottom>layout.scroll+layout.viewport_height())layout.scroll=bottom-layout.viewport_height();
    }
    Scroll(0);
  }
  void Scroll(float delta) {
    layout.scroll=std::clamp(layout.scroll+delta,0.f,layout.max_scroll());
    InvalidateGameList();
  }
  // The right margin is outside the cards. Keep its full 16 DIP hit area
  // even though the handle itself is only 6 DIP wide.
  bool OnScrollTrack(float x,float y) const {
    return layout.max_scroll()>0 && x>=layout.width-16 && x<layout.width &&
           y>=layout.header() && y<layout.footer();
  }
  float ThumbHeight() const {
    const float h=layout.viewport_height();
    return std::min(h,std::max(32.f,h*h/std::max(1.f,layout.content_height())));
  }
  float ThumbTop() const {
    const auto range=layout.max_scroll();
    return layout.header()+(range>0?(layout.viewport_height()-ThumbHeight())*layout.scroll/range:0);
  }
  void HoverScroll(bool over) {
    if(std::exchange(scroll_hover,over)!=over)InvalidateGameList();
  }
  void InvalidateGameList() {
    const auto scale=float(GetDpiForWindow(hwnd))/96;
    const RECT area{0,LONG(std::floor((layout.header()-2)*scale)),LONG(std::ceil(layout.width*scale)),
                    LONG(std::ceil(layout.footer()*scale))};
    InvalidateRect(hwnd,&area,FALSE);
  }
  void SetButtonHover(int slot) {
    if(slot==button_hover)return;
    const auto scale=float(GetDpiForWindow(hwnd))/96;
    const auto previous=std::exchange(button_hover,slot);
    auto repaint=[&](ViewRect r){
      const RECT area{LONG(std::floor(r.left*scale))-1,LONG(std::floor(r.top*scale))-1,
                      LONG(std::ceil(r.right*scale))+1,LONG(std::ceil(r.bottom*scale))+1};
      InvalidateRect(hwnd,&area,FALSE);
    };
    for(int changed:{previous,slot})if(changed>=0)repaint(layout.focus_button(changed));
    if((previous>=0 && previous!=8) || (slot>=0 && slot!=8))repaint(layout.theme_hint());
  }
  void SetExternalHover(ExternalHit hit) {
    const auto previous=std::exchange(external_hover,hit);
    if(previous==hit)return;
    if(previous.control==ExternalControl::ProjectLink || hit.control==ExternalControl::ProjectLink)InvalidateRect(hwnd,nullptr,FALSE);
    else InvalidateGameList();
  }
  DesktopFrame chrome;
  void PaintFrame() const {
    if(!BigPicture())chrome.Paint(hwnd,renderer.Colors(),language);
  }
  void HoverCaption(int hit) {
    if(!DesktopFrame::Button(hit))hit=0;
    if(std::exchange(chrome.hover,hit)!=hit)PaintFrame();
  }
  void Paint() {
    PAINTSTRUCT paint{};BeginPaint(hwnd,&paint);
    try {
      RECT rectangle{};GetClientRect(hwnd,&rectangle);
      if(rectangle.right<=0 || rectangle.bottom<=0){EndPaint(hwnd,&paint);return;}
      const float dpi=float(GetDpiForWindow(hwnd));
      const QSize pixels(rectangle.right,rectangle.bottom);
      if(surface.size()!=pixels)surface=QImage(pixels,QImage::Format_RGB32);
      surface.setDevicePixelRatio(dpi/96);
      const auto drag=DragPreview();
      QPainter canvas(&surface);
      if(BigPicture())renderer.DrawBigPicture(canvas,BigView(),rows,library,message,busy,menu_open,menu_selection,sdoj_external);
      else renderer.Draw(canvas,layout,rows,selected,hover,busy,message,active_game,false,focus,
          override_hint,&library,UpdateVisible(),drag?&*drag:nullptr,button_hover,sdoj_external,external_hover);
      if(!BigPicture() && layout.max_scroll()>0 && layout.viewport_height()>0) {
        const auto& colors=renderer.Colors();
        canvas.setRenderHint(QPainter::Antialiasing);
        canvas.setPen(Qt::NoPen);
        canvas.setBrush(QColor::fromRgb(thumb_grab?colors.accent:scroll_hover?colors.muted_text:colors.hover_border));
        canvas.drawRect(QRectF(layout.width-11,ThumbTop(),6,ThumbHeight()));
      }
      canvas.end();
      BITMAPINFO image{};
      image.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
      image.bmiHeader.biWidth=pixels.width();
      image.bmiHeader.biHeight=-pixels.height();
      image.bmiHeader.biPlanes=1;
      image.bmiHeader.biBitCount=32;
      image.bmiHeader.biCompression=BI_RGB;
      if(!SetDIBitsToDevice(paint.hdc,0,0,pixels.width(),pixels.height(),0,0,0,pixels.height(),
                            surface.constBits(),&image,DIB_RGB_COLORS))
        throw std::runtime_error("Cannot present launcher window");
      if (!paint_recorded) {
        Log(options.root,"first-paint width="+std::to_string(rectangle.right)+" height="+std::to_string(rectangle.bottom)+
            " dpi="+std::to_string(dpi)+" result=0");
        paint_recorded=true;
      }
    }catch(const std::exception& error){EndPaint(hwnd,&paint);throw;}
    EndPaint(hwnd,&paint);
  }
  void OpenSettings(QString failure={}) {
    if(busy || child || renderer.pageView)return;
    using Result=LibraryRenderer::SettingsResult;
    auto result=Result::Back;
    {
      ShowWindow(nickname_control,SW_HIDE);ShowWindow(save_control,SW_HIDE);
      const auto restore=qScopeGuard([&]{
        if(menu_controller)menu_controller->Reset();
        ShowWindow(nickname_control,SW_SHOWNA);ShowWindow(save_control,SW_SHOWNA);
        InvalidateRect(hwnd,nullptr,FALSE);
      });
      result=renderer.SettingsPage(nullptr,reinterpret_cast<quintptr>(hwnd),options.root,selected,
          rows[selected].provider || SelectedArcade() || (LauncherCatalogue()[selected].id=="sdoj" && sdoj_external),
          [this](QWidget* anchor){DataMenu(anchor);},failure,[this](const fs::path& path){OpenPath(hwnd,path);});
    }
    if(result==Result::Restored)restoredBackup=true;
    if(result==Result::DataSaved)Refresh();
    if(result==Result::Saved || result==Result::DataSaved || result==Result::Restored) {
      preferences_text=Ini::ReadText(ConfigPath(options.root));
      const auto ini=Ini::Parse(preferences_text);
      auto shared=ResolveSharedSettings(ini);
      menu_keys=shared.keyboard;
      PopulateDisplay(shared);UpdateOverrideHint(ini);
      if(menu_controller)menu_controller->SetMappings(ControllerMappings(ini));
    }
  }
  void Click(float x,float y) {
    focus=0;SetFocus(hwnd);
    InvalidateRect(hwnd,nullptr,FALSE);
    if(Inside(layout.big_picture_button(),x,y)){if(!busy&&!child)SetBigPicture(true);return;}
    if(Inside(layout.nickname(),x,y)) {
      if(IsWindowEnabled(nickname_control)){focus=2;SetFocus(nickname_control);}return;
    }
    if(Inside(layout.language_button(),x,y)) {
      if(busy||child)return;
      auto r=layout.language_button();
      auto host=std::unique_ptr<QWindow>(QWindow::fromWinId(WId(hwnd)));
      if(host) {
        auto chosen=renderer.LanguageMenu(host->mapToGlobal(QPoint(qRound(r.right),qRound(r.bottom))));
        if(chosen>=0)SelectLanguage(size_t(chosen));
      }
      return;
    }
    if(Inside(layout.side_button(),x,y)){ToggleSide();return;}
    if(Inside(layout.settings_button(),x,y)){OpenSettings();return;}
    if(UpdateVisible() && Inside(layout.update_badge(),x,y)){ShowUpdate();return;}
    if(Inside(layout.hidden_games(),x,y)){ToggleHiddenGames();return;}
    if(Inside(layout.theme_button(),x,y)){ToggleTheme();return;}
    if(Inside(layout.play(),x,y)) {LaunchSelected();return;}
    if(const auto game=GameAt(x,y))Select(*game);
  }
  static LRESULT CALLBACK Window(HWND window,UINT message,WPARAM first,LPARAM second) {
    App* app=reinterpret_cast<App*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE) {app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(second)->lpCreateParams);app->hwnd=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));}
    if(!app)return DefWindowProcW(window,message,first,second);
    try {
      if(message==cave::launcher::ActivationMessage()) {
        app->Activate();
        if(first)app->SetBigPicture(true);
        return 1;
      }
      switch(message) {
        case WM_NCCALCSIZE:{
          if(!app->BigPicture()) {
            // rgrc[0] is also the first RECT in NCCALCSIZE_PARAMS.
            auto& box=*reinterpret_cast<RECT*>(second);
            box=DesktopFrame::Visible(window,box);
            const int border=IsZoomed(window)?0:1;
            box.top+=DesktopFrame::Height(GetDpiForWindow(window));
            box.left+=border;box.right-=border;box.bottom-=border;
          }
          return 0;}
        case WM_NCPAINT:app->PaintFrame();return 0;
        case WM_NCACTIVATE:app->PaintFrame();return TRUE;
        case WM_NCHITTEST:
          if(app->BigPicture())return HTCLIENT;
          return DesktopFrame::Hit(window,{GET_X_LPARAM(second),GET_Y_LPARAM(second)});
        case WM_NCMOUSEMOVE:{
          app->HoverCaption(int(first));
          TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE|TME_NONCLIENT,window,0};
          TrackMouseEvent(&tracking);
          return 0;}
        case WM_NCMOUSELEAVE:app->HoverCaption(0);return 0;
        case WM_NCLBUTTONDBLCLK:
          if(first==HTCAPTION) {
            SendMessageW(window,WM_SYSCOMMAND,IsZoomed(window)?SC_RESTORE:SC_MAXIMIZE,0);
            return 0;
          }
          [[fallthrough]];
        case WM_NCLBUTTONDOWN:
          if(DesktopFrame::Button(int(first))) {
            SetForegroundWindow(window);
            SetCapture(window);
            app->chrome.pressed=app->chrome.hover=int(first);
            app->PaintFrame();
            return 0;
          }
          break;
        case WM_DROPFILES:{
          auto drop=reinterpret_cast<HDROP>(first);
          const auto count=DragQueryFileW(drop,0xffffffff,nullptr,0);
          std::wstring file(DragQueryFileW(drop,0,nullptr,0)+1,L'\0');
          file.resize(DragQueryFileW(drop,0,file.data(),UINT(file.size())));
          DragFinish(drop);
          if(count!=1 || app->child || app->busy || app->renderer.pageView)return 0;
          if(auto index=app->renderer.DropPackage(nullptr,app->options.root,file)) {
            app->install_card=*index;
            app->message=T(L"正在安装…");
            InvalidateRect(window,nullptr,FALSE);
          }
          return 0;
        }
        case WM_CREATE:{
          DragAcceptFiles(window,TRUE);
          const auto policy=DWMNCRP_DISABLED;
          DwmSetWindowAttribute(window,DWMWA_NCRENDERING_POLICY,&policy,sizeof(policy));
          SetWindowTextW(window,LauncherCaption().c_str());
          app->CreatePreferences();
          app->Refresh();
          app->StartUpdates();
          app->StartMenuController();
          return 0;
        }
        case WM_GETMINMAXINFO:{
          if(app->BigPicture())break;
          auto info=reinterpret_cast<MINMAXINFO*>(second);const auto scale=float(GetDpiForWindow(window))/96;
          info->ptMinTrackSize={LONG(720*scale),LONG(520*scale)};
          MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
          if(GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor)) {
            info->ptMaxPosition={monitor.rcWork.left-monitor.rcMonitor.left,monitor.rcWork.top-monitor.rcMonitor.top};
            info->ptMaxSize={monitor.rcWork.right-monitor.rcWork.left,monitor.rcWork.bottom-monitor.rcWork.top};
            info->ptMinTrackSize.x=std::min(info->ptMinTrackSize.x,(monitor.rcWork.right-monitor.rcWork.left)*9/10);
            info->ptMinTrackSize.y=std::min(info->ptMinTrackSize.y,(monitor.rcWork.bottom-monitor.rcWork.top)*9/10);
          }
          return 0;}
        case WM_MOVE:app->renderer.AlignSide();break;
        case WM_SIZE:{app->renderer.AlignSide();app->SetButtonHover(-1);app->SetExternalHover({});if(first==SIZE_MINIMIZED)return 0;
          app->chrome.ResizeRegion(window);
          const auto scale=float(GetDpiForWindow(window))/96;app->layout.width=LOWORD(second)/scale;app->layout.height=HIWORD(second)/scale;
          if(auto* page=app->renderer.pageView;page && page->isVisible())
            MoveWindow(reinterpret_cast<HWND>(page->winId()),0,0,LOWORD(second),HIWORD(second),TRUE);
          if(!app->BigPicture() && first==SIZE_RESTORED && !IsZoomed(window) && LOWORD(second) && HIWORD(second)) {
            RECT bounds{};
            if(GetWindowRect(window,&bounds))app->normal_window_size=cave::launcher::WindowSize{
              int(std::lround((bounds.right-bounds.left)/scale)),int(std::lround((bounds.bottom-bounds.top)/scale))};
          }
          if(!app->BigPicture())app->PositionPreferences();
          app->EnsureVisible();return 0;}
        case WM_DPICHANGED:{
          if(app->BigPicture()){app->FitBigPicture();return 0;}
          auto bounds=*reinterpret_cast<const RECT*>(second);
          if(!IsZoomed(window) && !IsIconic(window))bounds=FitToWorkArea(bounds);
          SetWindowPos(window,nullptr,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,
                       SWP_NOACTIVATE|SWP_NOZORDER);
          return 0;}
        case WM_DISPLAYCHANGE:
          if(app->BigPicture())app->FitBigPicture();
          break;
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:app->Paint();return 0;
        case WM_LBUTTONDOWN:{
          if(app->BigPicture())return 0;
          const auto scale=float(GetDpiForWindow(window))/96;
          const POINT point{GET_X_LPARAM(second),GET_Y_LPARAM(second)};
          app->ignore_card_release=false;
          if(app->OnScrollTrack(point.x/scale,point.y/scale)) {
            const auto offset=point.y/scale-app->ThumbTop();
            if(offset>=0 && offset<app->ThumbHeight()) {
              app->thumb_grab=offset;SetCapture(window);app->InvalidateGameList();
            } else {
              app->ignore_card_release=true;
              app->Scroll((offset<0?-1.f:1.f)*app->layout.viewport_height());
            }
            return 0;
          }
          app->external_pressed=app->ExternalControlAt(point.x/scale,point.y/scale);
          if(app->external_pressed.control!=ExternalControl::None){SetCapture(window);return 0;}
          if(!app->busy && !app->child) {
            if(const auto game=app->GameAt(point.x/scale,point.y/scale)) {
              const auto position=std::ranges::find(app->library.visible,*game)-app->library.visible.begin();
              const auto bounds=app->layout.card(size_t(position));
              app->card_press=CardPress{*game,point,point,{point.x/scale-bounds.left,point.y/scale-bounds.top}};
              app->focus=0;SetFocus(window);
              SetCapture(window);
            }
          }
          return 0;}
        case WM_LBUTTONUP:{
          if(const int hit=std::exchange(app->chrome.pressed,0)) {
            POINT point{GET_X_LPARAM(second),GET_Y_LPARAM(second)};
            ClientToScreen(window,&point);
            if(GetCapture()==window)ReleaseCapture();
            app->chrome.hover=0;
            app->PaintFrame();
            if(DesktopFrame::Hit(window,point)==hit) {
              const auto command=hit==HTCLOSE?SC_CLOSE:hit==HTMINBUTTON?SC_MINIMIZE:
                                 IsZoomed(window)?SC_RESTORE:SC_MAXIMIZE;
              SendMessageW(window,WM_SYSCOMMAND,command,0);
            }
            return 0;
          }
          if(app->thumb_grab) {
            app->thumb_grab.reset();
            if(GetCapture()==window)ReleaseCapture();
            app->InvalidateGameList();return 0;
          }
          if(std::exchange(app->ignore_card_release,false))return 0;
          const auto scale=float(GetDpiForWindow(window))/96;
          const float x=GET_X_LPARAM(second)/scale,y=GET_Y_LPARAM(second)/scale;
          if(app->BigPicture()){app->BigPictureClick(x,y);return 0;}
          if(const auto hit=std::exchange(app->external_pressed,ExternalHit{});hit.control!=ExternalControl::None) {
            if(GetCapture()==window)ReleaseCapture();
            if(app->ExternalControlAt(x,y)==hit) {
              if(hit.OpensDetails())app->OpenGamePage(hit.game,hit.control);
              else OpenPath(window,hit.url);
            }
            return 0;
          }
          const auto press=std::exchange(app->card_press,std::nullopt);
          if(GetCapture()==window)ReleaseCapture();
          if(press && press->dragged) {
            app->InvalidateGameList();
            if(const auto target=app->DropGameAt(x,y))app->MoveGame(press->game,*target);
          } else app->Click(x,y);
          return 0;}
        case WM_CAPTURECHANGED:case WM_CANCELMODE:
          if(std::exchange(app->chrome.pressed,0)) {
            if(GetCapture()==window)ReleaseCapture();
            app->chrome.hover=0;
            app->PaintFrame();
          }
          app->CancelPointerPress();return 0;
        case WM_ACTIVATEAPP:
          if(!first){app->CancelPointerPress();app->SetButtonHover(-1);app->SetExternalHover({});}break;
        case WM_CONTEXTMENU:
          if(app->BigPicture())return 0;
          if(reinterpret_cast<HWND>(first)==window) {
            app->GameContextMenu({GET_X_LPARAM(second),GET_Y_LPARAM(second)});
            return 0;
          }
          break;
        case WM_SETCURSOR:
          if(reinterpret_cast<HWND>(first)==window && LOWORD(second)==HTCLIENT && !app->card_press) {
            POINT point{};
            if(GetCursorPos(&point) && ScreenToClient(window,&point)) {
              const auto scale=float(GetDpiForWindow(window))/96;
              const auto hit=app->ExternalControlAt(point.x/scale,point.y/scale);
              if(!hit.url.empty() || (hit.OpensDetails() && !app->busy && !app->child)) {
                SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;
              }
            }
          }
          break;
        case WM_MOUSEMOVE:{
          if(app->BigPicture())return 0;
          if(app->chrome.pressed) {
            POINT point{GET_X_LPARAM(second),GET_Y_LPARAM(second)};
            ClientToScreen(window,&point);
            app->HoverCaption(DesktopFrame::Hit(window,point));
            return 0;
          }
          const auto scale=float(GetDpiForWindow(window))/96;const float x=GET_X_LPARAM(second)/scale,y=GET_Y_LPARAM(second)/scale;
          if(!app->tracking_mouse_leave) {
            TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,window,0};
            app->tracking_mouse_leave=TrackMouseEvent(&tracking)!=FALSE;
          }
          app->HoverScroll(app->OnScrollTrack(x,y));
          if(app->thumb_grab) {
            const auto travel=app->layout.viewport_height()-app->ThumbHeight();
            if(travel>0)app->Scroll((y-app->layout.header()-*app->thumb_grab)*app->layout.max_scroll()/travel-app->layout.scroll);
            return 0;
          }
          if(auto& press=app->card_press;press) {
            press->current={GET_X_LPARAM(second),GET_Y_LPARAM(second)};
            const auto dpi=GetDpiForWindow(window);
            press->dragged=press->dragged || std::abs(GET_X_LPARAM(second)-press->origin.x)>GetSystemMetricsForDpi(SM_CXDRAG,dpi) ||
                           std::abs(GET_Y_LPARAM(second)-press->origin.y)>GetSystemMetricsForDpi(SM_CYDRAG,dpi);
            if(press->dragged) {
              app->SetButtonHover(-1);
              app->SetExternalHover({});
              app->hover=-1;app->InvalidateGameList();
              SetCursor(LoadCursorW(nullptr,app->DropGameAt(x,y)?IDC_SIZEALL:IDC_NO));
              return 0;
            }
          }
          app->SetButtonHover(Inside(app->layout.theme_button(),x,y)?kThemeFocus:app->layout.footer_button_at(x,y));
          const auto hit=app->ExternalControlAt(x,y);
          app->SetExternalHover(hit.OpensDetails() && (app->busy||app->child)?ExternalHit{}:hit);
          const auto game=app->GameAt(x,y);
          const auto hover=game?int(*game):-1;
          if(hover!=app->hover){app->hover=hover;app->InvalidateGameList();}return 0;}
        case WM_MOUSELEAVE:
          app->tracking_mouse_leave=false;app->HoverScroll(false);
          app->SetButtonHover(-1);
          app->SetExternalHover({});
          if(app->hover!=-1){app->hover=-1;app->InvalidateGameList();}
          return 0;
        case WM_MOUSEWHEEL:
          if(app->renderer.pageView) {
            app->renderer.PageInput(GET_WHEEL_DELTA_WPARAM(first)<0?MenuKey::Down:MenuKey::Up);return 0;
          }
          if(app->BigPicture()){
            const bool down=GET_WHEEL_DELTA_WPARAM(first)<0;
            const bool vertical=app->menu_open || app->BigView().Portrait();
            app->BigPictureAction(vertical?(down?MenuKey::Down:MenuKey::Up):(down?MenuKey::Right:MenuKey::Left));
            return 0;
          }
          app->Scroll(-float(GET_WHEEL_DELTA_WPARAM(first))/WHEEL_DELTA*90);return 0;
        case WM_VSCROLL:
          switch(LOWORD(first)) {
            case SB_LINEUP:app->Scroll(-30);break;
            case SB_LINEDOWN:app->Scroll(30);break;
            case SB_PAGEUP:app->Scroll(-app->layout.viewport_height());break;
            case SB_PAGEDOWN:app->Scroll(app->layout.viewport_height());break;
            case SB_TOP:app->Scroll(-app->layout.scroll);break;
            case SB_BOTTOM:app->Scroll(app->layout.max_scroll());break;
          }
          return 0;
        case WM_KEYDOWN:{
          if(app->renderer.pageView){
            if(first==VK_ESCAPE)app->renderer.PageInput(MenuKey::Back);
            else if(first=='C' && (GetKeyState(VK_CONTROL)&0x8000) && !(GetKeyState(VK_MENU)&0x8000))
              app->renderer.CopyGuideSelection();
            return 0;
          }
          if(app->BigPicture()){app->BigPictureKeyboard(first,(second&(1L<<30))!=0);return 0;}
          if(first==VK_F11 && !(second&(1L<<30))){app->SetBigPicture(true);return 0;}
          if(app->card_press || app->external_pressed.control!=ExternalControl::None) {if(first==VK_ESCAPE)app->CancelPointerPress();return 0;}
          const auto& visible=app->library.visible;
          if(first==VK_UP || first==VK_NUMPAD8)app->MoveDesktopSelection(MenuKey::Up);
          else if(first==VK_DOWN || first==VK_NUMPAD2)app->MoveDesktopSelection(MenuKey::Down);
          else if(first==VK_LEFT)app->MoveDesktopSelection(MenuKey::Left);
          else if(first==VK_RIGHT)app->MoveDesktopSelection(MenuKey::Right);
          else if(first==VK_HOME && !visible.empty())app->Select(visible.front());
          else if(first==VK_END && !visible.empty())app->Select(visible.back());
          else if(first==VK_APPS || (first==VK_F10 && (GetKeyState(VK_SHIFT)&0x8000)))app->GameContextMenu({-1,-1});
          else if(first==VK_RETURN || first==VK_SPACE) {
            if(app->focus==kThemeFocus) {
              if(!(second&(1L<<30)))app->ToggleTheme();
            } else if(app->focus==kProjectLinkFocus) {
              if(const auto project=app->SelectedProjectUrl();!project.empty())OpenPath(window,project);
            } else if(app->focus>=4) {
              const auto rectangle=app->layout.focus_button(app->focus);
              app->Click((rectangle.left+rectangle.right)/2,(rectangle.top+rectangle.bottom)/2);
            } else app->LaunchSelected();
          }
          else if(first==VK_F5)app->ManualRefresh();
          else if(first==VK_PRIOR)app->Scroll(-app->layout.viewport_height());
          else if(first==VK_NEXT)app->Scroll(app->layout.viewport_height());
          return 0;}
        case WM_COMMAND:
          if(LOWORD(first)==kFullscreenControl) {
            const auto notification=HIWORD(first);
            if(notification==CBN_DROPDOWN) {
              // The native combo positions the selection after this notification.
              PostMessageW(window,kShowFirstDisplayChoice,0,0);
              return 0;
            }
            if(notification==CBN_SELENDOK ||
               (notification==CBN_SELCHANGE && !SendMessageW(app->fullscreen_control,CB_GETDROPPEDSTATE,0,0))) {
              app->DisplayChanged();
              return 0;
            }
          }
          if(LOWORD(first)==kSaveControl && HIWORD(first)==BN_CLICKED) {if(app->SavePreferences())InvalidateRect(window,nullptr,FALSE);return 0;}
          if(LOWORD(first)==kNicknameControl && HIWORD(first)==EN_CHANGE) {
            if(!app->loading_preferences){app->preferences_dirty=true;app->EnablePreferences();InvalidateRect(window,nullptr,FALSE);}return 0;
          }
          if((LOWORD(first)==kNicknameControl && HIWORD(first)==EN_SETFOCUS) ||
             (LOWORD(first)==kFullscreenControl && HIWORD(first)==CBN_SETFOCUS) || HIWORD(first)==BN_SETFOCUS) {
            app->focus=LOWORD(first)==kFullscreenControl?1:(LOWORD(first)==kNicknameControl?2:3);InvalidateRect(window,nullptr,FALSE);
          }break;
        case kShowFirstDisplayChoice:
          if(SendMessageW(app->fullscreen_control,CB_GETDROPPEDSTATE,0,0))
            SendMessageW(app->fullscreen_control,CB_SETTOPINDEX,0,0);
          return 0;
        case WM_DRAWITEM:
          if(first==kFullscreenControl) {
            app->DrawDisplayChoice(*reinterpret_cast<const DRAWITEMSTRUCT*>(second));return TRUE;
          }
          break;
        case WM_NOTIFY: {
          const auto& header=*reinterpret_cast<const NMHDR*>(second);
          if(header.hwndFrom==app->save_control && header.code==NM_CUSTOMDRAW) {
            const auto& item=*reinterpret_cast<const NMCUSTOMDRAW*>(second);
            if(item.dwDrawStage!=CDDS_PREPAINT)break;
            if(!app->PaintPreference(header.hwndFrom,item.hdc,item.uItemState&CDIS_SELECTED))
              return CDRF_DODEFAULT;
            return CDRF_SKIPDEFAULT;
          }
          break;
        }
        case WM_CTLCOLOREDIT:case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORBTN:case WM_CTLCOLORSTATIC: {
          const auto& colors=app->renderer.Colors();
          const bool field=message==WM_CTLCOLOREDIT || message==WM_CTLCOLORLISTBOX;
          const auto background=field?colors.card:colors.background;
          const auto text=field?colors.text:colors.secondary;
          const auto dc=reinterpret_cast<HDC>(first);
          const COLORREF fill=RGB(qRed(background),qGreen(background),qBlue(background));
          SetBkColor(dc,fill);SetDCBrushColor(dc,fill);
          SetTextColor(dc,RGB(qRed(text),qGreen(text),qBlue(text)));
          return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case kInspectionDone:app->InspectionDone();return 0;
        case kWorkDone:app->Complete();return 0;
        case kCopyProgress:
          if(app->work && app->work->copying && !app->close_requested) {
            const auto total=app->work->total.load(),copied=app->work->copied.load();
            app->message=std::wstring(T(L"正在复制并校验数据… "))+
                std::to_wstring(total?uint64_t(double(copied)/double(total)*100):0)+L"%";
            InvalidateRect(window,nullptr,FALSE);
          }return 0;
        case WM_INPUT:
          app->RawGameExitInput(reinterpret_cast<HRAWINPUT>(second));
          return DefWindowProcW(window,message,first,second);
        case WM_TIMER:
          if(first==kUpdateTimer)app->UpdateTick();
          else if(first==kChildTimer)app->ChildTick();
          else if(first==kMenuControllerTimer)app->MenuControllerTick();
          return 0;
        case WM_CLOSE:
          if(app->renderer.pageView){
            app->renderer.PageInput(MenuKey::Back);
            if(!app->renderer.pageView || !app->renderer.pageView->isVisible())PostMessageW(window,WM_CLOSE,0,0);
            return 0;
          }
          if(app->renderer.providers.install){app->message=T(L"正在安装…");InvalidateRect(window,nullptr,FALSE);return 0;}
          if(app->work && app->work->copying) {app->close_requested=true;app->work->cancelled=true;app->message=T(L"正在取消复制，请稍候…");InvalidateRect(window,nullptr,FALSE);return 0;}
          if(app->child){ShowWindow(window,SW_HIDE);return 0;}DestroyWindow(window);return 0;
        case WM_DESTROY:app->SaveLayout();app->renderer.CloseSide();if(app->work)app->work->alive=false;app->PersistSelection();
          if(app->form_font)DeleteObject(app->form_font);
          PostQuitMessage(0);return 0;
      }
    }catch(const std::exception& error){Log(app->options.root,error.what());Error(window,error.what(),&app->renderer);return 0;}
    return DefWindowProcW(window,message,first,second);
  }
  Options options;
  std::optional<WINDOWPLACEMENT> desktop_window;
  cave::launcher::BigPictureMode big_picture_mode{};
  LONG_PTR desktop_style{};
  bool game_focus_pending{};
  std::array<Binding,16> menu_keys=ResolveSharedSettings(Ini{}).keyboard;
  ExitKeys exit_keys_awaiting_release{};
  bool menu_open{};
  size_t menu_selection{};
  HWND fullscreen_control{},nickname_control{},save_control{};
  std::vector<DisplaySelection> display_choices;
  HFONT form_font{};
  bool preferences_available{},preferences_dirty{},loading_preferences{};
  std::string preferences_text;
  std::wstring override_hint;
  LibraryRenderer renderer{language};
  Layout layout;
  cave::launcher::GameLibrary library;
  struct CardPress { size_t game; POINT origin,current; struct {float x,y;} grab; bool dragged{}; };
  std::optional<CardPress> card_press;
  bool ignore_card_release{};
  bool sdoj_external{};
  ExternalHit external_hover{},external_pressed{};
  std::optional<cave::launcher::WindowSize> saved_window_size,normal_window_size;
  bool scroll_hover{};
  std::optional<float> thumb_grab;
  std::vector<Row> rows;
  size_t selected{};
  int hover{-1};
  int button_hover{-1};
  bool tracking_mouse_leave{};
  int focus{};
  bool busy{};
  bool paint_recorded{};
  bool close_requested{};
  std::wstring message;
  QImage surface;
  std::shared_ptr<Work> work;
  std::thread worker;
  InspectionQueue scanQueue{LauncherCatalogue().size()};
  std::shared_ptr<LibraryScan> scan;
  std::shared_ptr<Row> scanResult;
  std::thread scanWorker;
  update::State update_state;
  bool check_catalogue=true;
  std::function<update::Result()> update_fetch=update::Fetch;
  std::optional<update::Request> update_request,program_download;
  std::string download_failed_tag;
  std::optional<update::Release> ready_program;
  std::chrono::steady_clock::time_point program_retry{},next_update_refresh{};
  decltype(&update::DownloadProgram) download_program=update::DownloadProgram;
  decltype(&update::StartProgramWorker) start_update_worker=update::StartProgramWorker;
  bool update_auto{},update_dialog{},packaged_update{};
};
void Preview(const Options& options) {
  if(fs::exists(options.preview))throw std::runtime_error("Preserve the existing launcher preview");
  const auto ini=Ini::Load(EnsureConfig(options.root));
  language=options.language.value_or(cave::launcher::ReadLanguage(ini));
  const auto sdoj_external=cave::launcher::ReadSdojRecomp(ini);
  const auto big_picture_mode=cave::launcher::ReadBigPictureMode(ini);
  const bool portrait=options.big_picture && big_picture_mode==cave::launcher::BigPictureMode::Vertical;
  const UINT width=portrait?720:1080, height=portrait?1280:900;
  LibraryRenderer renderer{language};
  QImage bitmap(width,height,QImage::Format_RGB32);
  renderer.SetDesktopTheme(ini);
  QPainter canvas(&bitmap);
  size_t selected=1;
  if(!options.selection.empty())for(size_t index=0;index<LauncherCatalogue().size();++index)
    if(LauncherCatalogue()[index].id==options.selection)selected=index;
  auto rows=PreviewRows(options.root);
  if(options.selection.empty()) {
    rows[0].inspection.state="missing_data";rows[1].inspection.state="ready";rows[2].inspection.state="not_integrated";
    rows[0].inspection.data_state=DataState::Missing;rows[1].inspection.data_state=DataState::Verified;
  }
  Layout layout{1080,900,0};
  const auto caption=std::to_wstring(LauncherCatalogue().size())+T(L" 部作品 · 按需安装游戏数据");
  const cave::launcher::GameLibrary library(Ini::Parse(""));
  const auto position=std::size_t(std::ranges::find(library.visible,selected)-library.visible.begin());
  layout.scroll=std::clamp(layout.card(position).bottom-layout.footer(),0.f,layout.max_scroll());
  if(options.big_picture)renderer.DrawBigPicture(canvas,{float(width),float(height),library.visible.size(),position,big_picture_mode},
      rows,library,{},false,false,0,sdoj_external);
  else renderer.Draw(canvas,layout,rows,selected,-1,false,caption,{},true,0,{},&library,
      false,nullptr,-1,sdoj_external);
  canvas.end();
  if(!options.preview.parent_path().empty())fs::create_directories(options.preview.parent_path());
  if(!bitmap.save(QString::fromStdWString(options.preview.wstring()),"PNG"))
    throw std::runtime_error("Cannot write launcher preview");
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
  bool render_preview=false;
  try {
    Check(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"Initialize launcher COM");
    struct Apartment {~Apartment(){CoUninitialize();}} apartment;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto options=Arguments();
    render_preview=!options.preview.empty();
    LauncherQtArgs args;
    std::unique_ptr<QApplication> qt;
    if(render_preview || (options.game.empty() && options.update_action.empty()))
      qt=std::make_unique<QApplication>(args.argc,args.argv);
    if(render_preview){Preview(options);return 0;}
    if(options.update_action.empty() && options.data.empty()) cave::launcher::reports::PruneLogs(options.root);
    if(!options.update_action.empty()) {
      try {
        language=cave::launcher::ReadLanguage(Ini::Load(ConfigPath(options.root)));
      }catch(...){language=Language::English;}
      try {return update::RunProgramWorker(options.root,options.update_action,options.update_parent);}
      catch(const std::exception& error) {
        Log(options.root,"program-update-install: "+std::string(error.what()));
        StartupNotice(T(L"更新未完成。请关闭正在使用合集文件的程序，然后重新打开启动器。"));
        return 2;
      }
    }
    const auto recovery=update::RecoveryPending(options.root);
    if(!options.game.empty()) {
      if(recovery)throw std::runtime_error("Open the launcher to finish update recovery.");
      try {backup::UpgradeConfig(options.root);}
      catch(const std::exception& e){Log(options.root,e.what());}
      const auto ini=Ini::Load(EnsureConfig(options.root));
      const auto* arcade=FindArcadeRecomp(options.game);
      const bool eandis=options.game=="sdoj" && cave::launcher::ReadSdojRecomp(ini);
      RunningGame running(options.root);
      const auto* provider=NativeChoice(nativeRegistry.providers,ini,options.game,FindLauncherGame(options.game).backend=="external");
      std::unique_ptr<QTemporaryDir> playback;
      bool xbox=false;
      if(!options.watch.empty() && !provider) {
        if(eandis || options.game!="sdoj" || options.watch.contains(':'))throw std::runtime_error("Select EVAC for native replay playback.");
        const auto parent=options.root/"user-data"/"sdoj";
        if(DataChild(options.root,"user-data/sdoj")!=parent)throw std::runtime_error("Invalid replay profile path");
        fs::create_directories(parent);
        playback=std::make_unique<QTemporaryDir>(QString::fromStdWString((parent/"watch-XXXXXX").native()));
        if(!playback->isValid())throw std::runtime_error("Cannot create temporary replay profile");
        options.profile=Utf8(fs::path(playback->path().toStdWString()).filename());
      }
      if(arcade || eandis || provider)running.external_session.emplace(options.root);
      LaunchSpec spec;
      if(provider)spec=PrepareNativeWindows(*provider,options.root,ini,options.profile,options.data,options.watch);
      else if(arcade)spec=cave::launcher::PrepareArcadeRecomp(*arcade,options.root,ini,options.profile,options.data);
      else if(eandis)spec=cave::launcher::PrepareSdojRecomp(options.root,ini,options.data,GetDpiForSystem(),options.profile,SdojFullscreenMode());
      else spec=PrepareLaunch(FindGame(options.game),options.root,ini,
          LaunchProfile(options.root,ini,FindGame(options.game),options.profile,options.data),options.data);
      if(playback)xbox=StageSdojReplay(spec.paths,options.watch);
      running.active_game=spec.game;
      if(arcade)cave::launcher::SetArcadeFullscreen(spec,ResolveSharedSettings(ini).fullscreen);
      auto shortcuts=ReadGameExitShortcuts(ini,options.root,spec.game);
      running.child.emplace(StartGame(spec,running.external_session?spec.executable.parent_path():fs::path{}));
      if(playback && !NavigateSdojReplay(*running.child,ResolveSettings(ini,"sdoj"),xbox))
        Log(options.root,"Replay navigation cancelled or timed out");
      running.WaitDirect(std::move(shortcuts));
      const auto& child=*running.child;
      const auto code=child.ExitCode().value_or(1);
      if(!running.external_session)cave::launcher::reports::RecordProcessExit(options.root,spec.game,child.pid(),child.CreationTime(),code,running.close_shortcut);
      return int(code);
    }
    cave::launcher::LauncherInstance instance_guard(options.root);
    if(!instance_guard.ActivateOrAcquire(options.big_picture))return 0;
    if(recovery){update::StartProgramWorker(options.root,L"recover");return 0;}
    try {backup::UpgradeConfig(options.root);}
    catch(const std::exception& e){Log(options.root,e.what());}
    App app(std::move(options));
    WNDCLASSEXW definition{};definition.cbSize=sizeof(definition);definition.style=CS_HREDRAW|CS_VREDRAW|CS_DBLCLKS;definition.lpfnWndProc=App::Window;definition.hInstance=instance;
    definition.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    definition.hIcon=BrandIcon(instance,GetSystemMetrics(SM_CXICON));
    definition.hIconSm=BrandIcon(instance,GetSystemMetrics(SM_CXSMICON));definition.lpszClassName=kWindowClass;
    if(!RegisterClassExW(&definition))throw std::runtime_error("Cannot register launcher window");
    RECT rectangle{0,0,1080,900};AdjustWindowRectEx(&rectangle,WS_OVERLAPPEDWINDOW,FALSE,0);
    const auto window=CreateWindowExW(0,kWindowClass,kWindowTitle,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,
        rectangle.right-rectangle.left,rectangle.bottom-rectangle.top,nullptr,nullptr,instance,&app);
    if(!window)throw std::runtime_error("Cannot create launcher window");
    FitInitialWindow(window,app.saved_window_size,app.layout.game_count);
    app.RestoreLayout();
    if(app.options.big_picture)app.SetBigPicture(true,true);
    // Compose the grid and its native controls together before the first reveal.
    BOOL cloak=TRUE;
    const bool cloaked=SUCCEEDED(DwmSetWindowAttribute(window,DWMWA_CLOAK,&cloak,sizeof(cloak)));
    ShowWindow(window,app.BigPicture()?SW_SHOWNORMAL:app.renderer.restoreMaximized?SW_SHOWMAXIMIZED:show);
    if(IsWindowVisible(window) && !IsIconic(window)) {
      RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_ALLCHILDREN);
      GdiFlush();
    }
    if(cloaked) {
      cloak=FALSE;
      Check(DwmSetWindowAttribute(window,DWMWA_CLOAK,&cloak,sizeof(cloak)),"Reveal launcher window");
    }
    if(!app.BigPicture() && app.renderer.reopenSide)app.ShowSide();
    instance_guard.Publish(window);
    MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){if(app.Input(message))continue;TranslateMessage(&message);DispatchMessageW(&message);}
    return 0;
  }catch(const std::exception& error){
    if(render_preview)std::fprintf(stderr,"Launcher preview: %s\n",error.what());
    else Error(nullptr,error.what());
    return 2;
  }
}
