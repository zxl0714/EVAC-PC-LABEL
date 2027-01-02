// Exercise the production window/click/save paths in hidden, fixture-owned
// windows. No desktop input, external editor, game or network is involved.
#include "../../common/solo_input.h"
#include <Windows.h>
#include <shellapi.h>
#include <ShlObj.h>
#include <bcrypt.h>
#include <filesystem>
#include <cstring>
#include <vector>
#include <commctrl.h>
#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QTextLayout>
#include "common/community/sdk/client.h"
#include <QButtonGroup>
#include <QPushButton>
#include <QStackedWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QClipboard>
#include <QDialog>
#include <QTableWidget>
#include <QTabBar>
#include <QScrollArea>
#include <QVBoxLayout>
#include "../../launcher/rankings.h"
#include <QScrollBar>
#include <QWheelEvent>
#include <QRawFont>
#include <QLabel>
#include <QTimer>
#include <QMouseEvent>
static std::vector<std::filesystem::path> opened_paths;
static unsigned unexpected_dialogs{};
static unsigned show_requests{},foreground_requests{};
static int last_show_request{};
static std::vector<int> nickname_responses;
static std::vector<std::wstring> nickname_details;
static std::vector<int> update_responses;
static std::vector<std::wstring> update_notices;
static HWND update_foreground{};
static int held_exit_key{};
static bool update_dialog_failure{};
static HWND WINAPI FixtureGetForeground(){return update_foreground?update_foreground:GetForegroundWindow();}
static BOOL WINAPI FixtureVisible(HWND window){return window==update_foreground?TRUE:IsWindowVisible(window);}
static SHORT WINAPI FixtureKeyState(int key){return key==held_exit_key?SHRT_MIN:0;}
static RAWINPUT direct_game_key{};
static UINT WINAPI FixtureRawInput(HRAWINPUT handle,UINT command,LPVOID data,PUINT size,UINT header) {
  if(handle==reinterpret_cast<HRAWINPUT>(&direct_game_key) && command==RID_INPUT && data && *size>=sizeof(RAWINPUT)) {
    std::memcpy(data,&direct_game_key,sizeof(RAWINPUT));
    return sizeof(RAWINPUT);
  }
  return GetRawInputData(handle,command,data,size,header);
}
struct PaintRequest { HWND window; RECT area; bool whole; BOOL erase; };
static std::vector<PaintRequest> paint_requests;
static BOOL WINAPI FixtureInvalidate(HWND window,const RECT* area,BOOL erase) {
  paint_requests.push_back({window,area?*area:RECT{},!area,erase});
  return InvalidateRect(window,area,erase);
}
static HRESULT WINAPI FixtureNicknameDialog(const TASKDIALOGCONFIG* config,int* result,int*,BOOL*) {
  if(config->cButtons==2 && config->pButtons[0].nButtonID==IDYES && config->pButtons[1].nButtonID==IDCANCEL) {
    if(update_dialog_failure)return E_FAIL;
    if(update_responses.empty()){++unexpected_dialogs;return E_FAIL;}
    update_notices.emplace_back(config->pszMainInstruction);
    *result=update_responses.front();update_responses.erase(update_responses.begin());return S_OK;
  }
  if(nickname_responses.empty()) {++unexpected_dialogs;return E_FAIL;}
  if(config->nDefaultButton!=IDCANCEL || config->cButtons!=2 || config->pButtons[0].nButtonID!=IDCANCEL ||
      config->pButtons[1].nButtonID!=IDYES || !(config->dwFlags&TDF_ALLOW_DIALOG_CANCELLATION)) {
    ++unexpected_dialogs;return E_FAIL;
  }
  nickname_details.emplace_back(config->pszExpandedInformation);
  *result=nickname_responses.front();nickname_responses.erase(nickname_responses.begin());return S_OK;
}
static BOOL WINAPI FixtureShowWindow(HWND window,int command) {
  // Exercise sibling visibility while keeping the test host off the desktop.
  if(GetWindowLongPtrW(window,GWL_STYLE)&WS_CHILD)return ShowWindow(window,command);
  ++show_requests;last_show_request=command;return TRUE;
}
static BOOL WINAPI FixtureForeground(HWND) {++foreground_requests;return TRUE;}
static HINSTANCE WINAPI FixtureOpen(HWND,LPCWSTR verb,LPCWSTR file,LPCWSTR parameters,LPCWSTR directory,int show) {
  if(!verb || std::wstring_view(verb)!=L"open" || parameters || directory || show!=SW_SHOWNORMAL)
    return nullptr;
  opened_paths.emplace_back(file);return reinterpret_cast<HINSTANCE>(33);
}
static int WINAPI FixtureDialog(HWND,LPCWSTR,LPCWSTR,UINT) {
  ++unexpected_dialogs;return IDNO;
}
#define ShellExecuteW FixtureOpen
#define MessageBoxW FixtureDialog
#define ShowWindow FixtureShowWindow
#define SetForegroundWindow FixtureForeground
#define InvalidateRect FixtureInvalidate
#define GetForegroundWindow FixtureGetForeground
#define IsWindowVisible FixtureVisible
#define GetAsyncKeyState FixtureKeyState
#define GetRawInputData FixtureRawInput
#include "../../launcher/main.cpp"
#include "launcher/input_devices.h"
#include "launcher/guide_sections.h"
#undef GetRawInputData
#undef GetAsyncKeyState
#undef IsWindowVisible
#undef GetForegroundWindow
#undef InvalidateRect
#undef SetForegroundWindow
#undef ShowWindow
#undef MessageBoxW
#undef ShellExecuteW
#include <iostream>

namespace {
unsigned checks{};
void Require(bool okay,const char* reason) {
  ++checks;if(!okay)throw std::runtime_error(reason);
}
void Write(const fs::path& path,std::string_view text) {
  fs::create_directories(path.parent_path());
  std::ofstream file(path,std::ios::binary);file<<text;
  if(!file)throw std::runtime_error("Cannot create launcher fixture");
}
std::wstring ControlText(HWND control) {
  std::wstring text(size_t(GetWindowTextLengthW(control))+1,L'\0');
  GetWindowTextW(control,text.data(),int(text.size()));text.resize(text.size()-1);return text;
}
struct Fixture {
  fs::path directory,root;
  Fixture() {
    std::array<unsigned char,16> nonce{};
    Require(BCryptGenRandom(nullptr,nonce.data(),ULONG(nonce.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)>=0,"Fixture nonce");
    std::wstring name=L"cave-launcher-check-";
    constexpr wchar_t hex[]=L"0123456789abcdef";
    for(const auto byte:nonce){name+=hex[byte>>4];name+=hex[byte&15];}
    directory=fs::temp_directory_path()/name;
    Require(fs::create_directory(directory),"Fixture directory collision");
    const auto install=directory/FromUtf8("合集 空格");
    fs::create_directory(install);
    root=fs::canonical(install);
  }
  ~Fixture() {
    if(directory.parent_path()==fs::temp_directory_path() && directory.filename().native().starts_with(L"cave-launcher-check-")) {
      std::error_code error;fs::remove_all(directory,error);
    }
  }
};
struct Frame {
  App app;
  explicit Frame(const fs::path& root,std::string_view selection={},bool minimized=false):app(Options{.root=root,.selection=std::string(selection)}) {
    // Keep player config bytes intact while replacing only network I/O.
    app.check_catalogue=false;
    app.update_fetch=[]{return update::Result{false,{},"fixture transport"};};
    Require(CreateWindowExW(0,kWindowClass,kWindowTitle,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|(minimized?WS_MINIMIZE:0),
        0,0,1080,900,nullptr,nullptr,GetModuleHandleW(nullptr),&app)!=nullptr,"Create hidden production launcher window");
    Settle();Require(app.preferences_available,"Load quick settings");
  }
  void Settle() {
    for(unsigned n=0;n<8 && (app.worker.joinable() || app.work);++n) {if(app.worker.joinable())app.worker.join();if(app.work)app.Complete();}
    MSG message{};
    for(size_t n=0;app.scanWorker.joinable();++n) {
      Require(n<=LauncherCatalogue().size(),"Library scan did not settle");
      Require(WaitForSingleObject(app.scanWorker.native_handle(),10000)==WAIT_OBJECT_0,"Timed out waiting for inspection");
      Require(PeekMessageW(&message,app.hwnd,kInspectionDone,kInspectionDone,PM_REMOVE)!=0,"Missing inspection result");
      DispatchMessageW(&message);
    }
  }
  ~Frame() {Settle();if(app.hwnd && IsWindow(app.hwnd))DestroyWindow(app.hwnd);}
  void Click(ViewRect rectangle) {
    const auto scale=float(GetDpiForWindow(app.hwnd))/96;
    const auto point=MAKELPARAM(int((rectangle.left+rectangle.right)/2*scale),int((rectangle.top+rectangle.bottom)/2*scale));
    App::Window(app.hwnd,WM_LBUTTONUP,0,point);
    Require(unexpected_dialogs==0,"Click raised an unexpected dialog");
  }
};
void Restart(const fs::path& root,std::wstring_view code,std::wstring_view nickname,std::wstring_view game=L"futari");
void UpdateChecks() {
  Fixture fixture;Frame frame(fixture.root);auto& app=frame.app;
  app.update_request.reset();app.update_auto=true;
  Write(ConfigPath(fixture.root),"[collection]\ncheck_for_updates=true\n");
  app.update_state={};
  app.update_fetch=[]{return update::Result{true,update::Release{"v0.1",std::string(update::kReleasePrefix)+"v0.1",""},{}};};
  app.next_update_refresh={};
  app.UpdateTick();
  for(unsigned n=0;n<200 && app.update_request;++n){Sleep(5);app.UpdateTick();}
  Require(app.update_state.checked && app.update_state.latest && app.update_state.latest->tag=="v0.1" &&
          app.next_update_refresh>std::chrono::steady_clock::now(),"An open launcher did not recheck for updates");
  app.update_state.latest=update::Release{"v9.0",std::string(update::kReleasePrefix)+"v9.0","Authored UI fixture"};
  const auto before=update_notices.size();
  app.UpdateTick();Require(update_notices.size()==before && app.update_state.notified.empty(),"Hidden launcher displayed/marked reminder");
  update_foreground=app.hwnd;app.busy=true;app.UpdateTick();app.busy=false;
  Require(update_notices.size()==before && app.update_state.notified.empty(),"Busy launcher reminder");
  app.child.emplace();app.UpdateTick();app.child.reset();
  Require(update_notices.size()==before && app.update_state.notified.empty(),"Running game reminder");
  app.preferences_dirty=true;app.UpdateTick();app.preferences_dirty=false;
  Require(update_notices.size()==before,"Nickname editing interrupted");
  update_dialog_failure=true;bool failed=false;
  try{app.ShowUpdate();}catch(...){failed=true;}update_dialog_failure=false;
  Require(failed && app.update_state.notified.empty(),"Failed dialog counted as shown");
  update_responses.push_back(IDCANCEL);app.UpdateTick();
  Require(update_notices.size()==before+1 && app.update_state.notified.contains("v9.0"),"Visible reminder missing");
  app.UpdateTick();Require(update_notices.size()==before+1,"Same session repeated reminder");
  app.update_state=update::Load(fixture.root);app.UpdateTick();
  Require(update_notices.size()==before+1,"Cold state repeated reminder");
  app.update_state.latest=update::Release{"v9.1",std::string(update::kReleasePrefix)+"v9.1","Next release"};
  update_responses.push_back(IDYES);app.UpdateTick();
  Require(update_notices.size()==before+2,"Next release not announced");
  Require(!opened_paths.empty() && opened_paths.back()==FromUtf8(std::string(update::kReleasePrefix)+"v9.1"),"Notice did not open release page");
  Write(ConfigPath(fixture.root),"[collection]\ncheck_for_updates=false\n");
  app.ManualRefresh();frame.Settle();
  Require(!app.update_auto,"Refresh ignored disabled update setting");
  app.update_state.latest=update::Release{"v9.2",std::string(update::kReleasePrefix)+"v9.2","Pending release"};
  app.UpdateTick();Require(update_notices.size()==before+2,"Disabled updates displayed pending reminder");
  Write(ConfigPath(fixture.root),"[collection]\ncheck_for_updates=true\n");
  app.update_state.checked=update::Now();app.ManualRefresh();frame.Settle();
  Require(app.update_auto && !app.update_request,"Refresh ignored enabled setting or bypassed cache");
  update_responses.push_back(IDCANCEL);app.UpdateTick();
  Require(update_notices.size()==before+3,"Reenabled reminder missing");

  app.packaged_update=true;
  app.update_state.notified.erase("v9.2");
  app.update_state.latest->program=update::ProgramAsset{
    "https://github.com/zxl0714/EVAC-PC-LABEL/releases/download/v9.2/EVAC-PC-LABEL-v9.2-win-x64.zip",
    std::string(64,'a'),123};
  app.download_program=[](const fs::path&,const update::Release&){throw std::runtime_error("offline fixture");};
  app.UpdateTick();
  Require(app.program_download.has_value() && !app.ProgramReady() && app.UpdateVisible(),
          "A pending download hid the update indicator or counted as installable");
  const auto settle_download=[&] {
    for(unsigned n=0;n<200 && app.program_download;++n) {
      Sleep(5);
      app.UpdateTick();
    }
    Require(!app.program_download,"Program download fixture did not finish");
  };
  update_responses.push_back(IDCANCEL);
  settle_download();
  Require(!app.ProgramReady() && update_notices.size()==before+4 && app.update_state.notified.contains("v9.2"),
          "Failed download did not offer the release page once");
  app.UpdateTick();
  Require(!app.program_download,"Failed download immediately retried");
  update_responses.push_back(IDYES);frame.Click(app.layout.update_badge());
  Require(update_notices.size()==before+5 && !opened_paths.empty() &&
          opened_paths.back()==FromUtf8(std::string(update::kReleasePrefix)+"v9.2") && !app.close_requested,
          "Update indicator did not offer the release page before the download finished");
  app.program_retry={};
  app.download_program=[](const fs::path&,const update::Release&){};
  app.UpdateTick();settle_download();
  Require(app.ProgramReady() && update_notices.size()==before+5,"Verified update required a modal announcement");
  app.child.emplace();frame.Click(app.layout.update_badge());app.child.reset();
  Require(update_notices.size()==before+5,"Update opened during play");
  update_responses.push_back(IDCANCEL);frame.Click(app.layout.update_badge());
  Require(app.ProgramReady() && update_notices.back().ends_with(L"v9.2"),"Update badge did not open the matching release");
  static std::wstring requested_update;
  requested_update.clear();
  app.start_update_worker=[](const fs::path& root,std::wstring_view action){
    if(!fs::is_regular_file(ConfigPath(root)))throw std::runtime_error("Incorrect update root");
    requested_update=action;
  };
  update_responses.push_back(IDYES);frame.Click(app.layout.update_badge());
  Require(app.close_requested && requested_update==L"v9.2" &&
          update::Load(fixture.root).latest->program==app.update_state.latest->program,"Restart lost the verified release asset");
  update_foreground=nullptr;
}
void CoverLayoutChecks() {
  Fixture fixture;
  Write(fixture.root/"user-data/config.ini","[collection]\nlanguage=en\nselected_game=espgaluda\ncheck_for_updates=false\n");
  {
    Frame frame(fixture.root);auto& app=frame.app;
    Require(Catalogue()[app.selected].id=="espgaluda","Cover grid did not restore its selected game");
    for(const auto dimensions:std::array{std::pair{720.f,520.f},std::pair{1080.f,900.f},std::pair{1280.f,720.f}}) {
      app.layout.width=dimensions.first;app.layout.height=dimensions.second;
      Require(app.layout.columns()>1,"Representative cover window did not form a grid");
      for(size_t index=0;index<LauncherCatalogue().size();++index) {
        app.Select(app.library.visible[index]);frame.Settle();
        const auto card=app.layout.card(index);
        const auto visible=std::min(card.bottom,app.layout.footer())-std::max(card.top,app.layout.header());
        Require(visible>=std::min(card.bottom-card.top,app.layout.viewport_height())-1,
                "Selected cover is outside the visible grid viewport");
        Require(card.left>=app.layout.margin()-1 && card.right<=app.layout.width-app.layout.margin()+1,
                "Cover lies outside the grid width");
      }
      App::Window(app.hwnd,WM_KEYDOWN,VK_HOME,0);frame.Settle();
      Require(app.selected==0,"Cover Home did not select the first game");
      App::Window(app.hwnd,WM_KEYDOWN,VK_DOWN,0);frame.Settle();
      Require(app.VisiblePosition()==app.layout.columns(),"Cover Down did not select the next row");
      App::Window(app.hwnd,WM_KEYDOWN,VK_RIGHT,0);frame.Settle();
      Require(app.VisiblePosition()==app.layout.columns()+1,"Cover Right did not select the next column");
      App::Window(app.hwnd,WM_KEYDOWN,VK_UP,0);frame.Settle();
      Require(app.VisiblePosition()==1,"Cover Up did not preserve its column");
    }
    app.Select(Catalogue().size()-1);frame.Settle();
    Require(Catalogue()[app.selected].id=="rtype-final" &&
            app.rows[app.selected].inspection.state=="missing_data" &&
            !CanPlay(app.rows[app.selected].inspection), "R-Type Final should ask for a disc when its folder is empty");
  }
  const auto saved=Ini::Load(ConfigPath(fixture.root));
  Require(saved.Get("collection","selected_game")->text==Catalogue().back().id,
          "Cover selection was not retained at close");
}
void WindowSizeChecks() {
  Fixture fixture;
  Write(fixture.root/"user-data/config.ini","[collection]\ncheck_for_updates=false\nlauncher_layout=banner\n"
        "launcher_banner_width=1150\nlauncher_banner_height=800\n");
  {
    cave::launcher::WindowSize expected{};
    {
      Frame frame(fixture.root);auto& app=frame.app;
      Require(!app.saved_window_size,"Legacy banner dimensions overrode the grid default");
      MONITORINFO monitor{sizeof(MONITORINFO)};
      Require(GetMonitorInfoW(MonitorFromWindow(app.hwnd,MONITOR_DEFAULTTONEAREST),&monitor),"Read resize work area");
      const auto work=monitor.rcWork;
      const auto dpi=GetDpiForWindow(app.hwnd);
      const auto target=cave::launcher::RestoreWindowSize({804,568},work.right-work.left,work.bottom-work.top,dpi);
      Require(SetWindowPos(app.hwnd,nullptr,work.left,work.top,target.width,target.height,SWP_NOZORDER|SWP_NOACTIVATE),
              "Resize the launcher within the monitor work area");
      frame.Settle();
      RECT bounds{};
      Require(GetWindowRect(app.hwnd,&bounds) && dpi,"Measure resized launcher");
      expected={MulDiv(bounds.right-bounds.left,96,dpi),MulDiv(bounds.bottom-bounds.top,96,dpi)};
      Require(app.normal_window_size && app.normal_window_size->width==expected.width &&
              app.normal_window_size->height==expected.height,"Resize did not record the actual window bounds");
      App::Window(app.hwnd,WM_SIZE,SIZE_MAXIMIZED,MAKELPARAM(1800,1000));
      App::Window(app.hwnd,WM_SIZE,SIZE_MINIMIZED,0);
      Require(app.normal_window_size->width==expected.width && app.normal_window_size->height==expected.height,
              "Maximize/minimize replaced the remembered normal size");
      SendMessageW(app.hwnd,WM_CLOSE,0,0);
      Require(!IsWindow(app.hwnd),"Normal close did not destroy the resized launcher");
    }
    const auto saved=cave::launcher::ReadWindowSize(Ini::Load(ConfigPath(fixture.root)));
    std::cout<<"Normal window size: measured "<<expected.width<<"x"<<expected.height
             <<", saved "<<(saved?saved->width:0)<<"x"<<(saved?saved->height:0)<<"\n";
    Require(saved && saved->width==expected.width && saved->height==expected.height,"Normal close did not save window size");
    {
      Frame frame(fixture.root);auto& app=frame.app;
      FitInitialWindow(app.hwnd,app.saved_window_size);
      RECT bounds{};GetWindowRect(app.hwnd,&bounds);const auto scale=float(GetDpiForWindow(app.hwnd))/96;
      Require(std::abs((bounds.right-bounds.left)/scale-expected.width)<=1 &&
              std::abs((bounds.bottom-bounds.top)/scale-expected.height)<=1,
              "Restart did not restore the normal window dimensions");

      MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
      Require(GetMonitorInfoW(MonitorFromWindow(app.hwnd,MONITOR_DEFAULTTONEAREST),&monitor),"Read fixture monitor");
      const auto& work=monitor.rcWork;
      const auto original=bounds;
      // A window scaled for a denser display can extend beyond its work area.
      RECT suggested{work.left,work.top-80,work.right+80,work.bottom};
      const auto dpi=GetDpiForWindow(app.hwnd);
      SendMessageW(app.hwnd,WM_DPICHANGED,MAKELONG(dpi,dpi),reinterpret_cast<LPARAM>(&suggested));
      GetWindowRect(app.hwnd,&bounds);
      Require(bounds.left>=work.left && bounds.top>=work.top && bounds.right<=work.right && bounds.bottom<=work.bottom,
              "DPI change moved launcher window controls outside the work area");
      SendMessageW(app.hwnd,WM_DPICHANGED,MAKELONG(dpi,dpi),reinterpret_cast<LPARAM>(&original));
      GetWindowRect(app.hwnd,&bounds);
      Require(EqualRect(&bounds,&original),"DPI change modified a window that already fit the work area");
    }
  }
  {
    Frame frame(fixture.root);auto& app=frame.app;
    app.Select(Catalogue().size()-1);frame.Settle();
    const auto games=app.layout.game_count;
    app.layout.game_count=Catalogue().size();
    FitInitialWindow(app.hwnd,{},app.layout.game_count);frame.Settle();
    Require(app.normal_window_size.has_value(),"Save a pre-arcade default window size");
    const auto previous=app.normal_window_size;
    app.layout.game_count=games;
    FitInitialWindow(app.hwnd,previous,games);frame.Settle();
    ShowWindow(app.hwnd,SW_SHOWNOACTIVATE);frame.Settle();UpdateWindow(app.hwnd);
    MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);GetMonitorInfoW(MonitorFromWindow(app.hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
    const auto dpi=GetDpiForWindow(app.hwnd);const auto scale=float(dpi)/96;
    const RECT border{0,0,2,DesktopFrame::Height(dpi)+1};
    const auto full_height=(cave::launcher::kCoverHeaderHeight+cave::launcher::kFooterHeight+
        3*cave::launcher::CoverHeight(cave::launcher::kCoverPreferredWidth)+2*cave::launcher::kCoverRowGap)*scale+border.bottom-border.top;
    if(full_height<=monitor.rcWork.bottom-monitor.rcWork.top-24*scale) {
      std::cout<<"Full library: client="<<app.layout.width<<"x"<<app.layout.height
               <<" content="<<app.layout.content_height()<<" viewport="<<app.layout.viewport_height()<<"\n";
      Require(app.layout.max_scroll()==0,"Full-library initial size leaves a small scroll range");
      Require(!(GetWindowLongPtrW(app.hwnd,GWL_STYLE)&WS_VSCROLL),"A fitting library retains a scrollbar");
      Require(app.layout.card(games-1).bottom<=app.layout.footer(),"Saved default dimensions clipped the new arcade card");
    }
  }
  {
    Frame frame(fixture.root);auto& app=frame.app;
    Require(app.saved_window_size.has_value(),"First launch did not save its cover grid size");
    FitInitialWindow(app.hwnd,app.saved_window_size);frame.Settle();
    RECT bounds{},client{};
    Require(GetWindowRect(app.hwnd,&bounds) && GetClientRect(app.hwnd,&client) &&
            bounds.right-bounds.left==client.right+2 &&
            bounds.bottom-bounds.top==client.bottom+DesktopFrame::Height(GetDpiForWindow(app.hwnd))+1,
            "Restored desktop window did not reserve the custom frame");
    auto hit=[&](int x,int y){
      return SendMessageW(app.hwnd,WM_NCHITTEST,0,MAKELPARAM(x,y));
    };
    const int mid=(bounds.left+bounds.right)/2;
    const int bar=bounds.top+DesktopFrame::Height(GetDpiForWindow(app.hwnd))/2;
    const int button=DesktopFrame::ButtonWidth(GetDpiForWindow(app.hwnd));
    const auto region=CreateRectRgn(0,0,0,0);
    const bool square=region && GetWindowRgn(app.hwnd,region)==SIMPLEREGION &&
        PtInRegion(region,0,0) && PtInRegion(region,bounds.right-bounds.left-1,0);
    if(region)DeleteObject(region);
    Require(square,"Title bar corners must reach the outer pixels");
    Require(hit(bounds.left,bar)==HTLEFT && hit(bounds.right-1,bar)==HTRIGHT &&
            hit(mid,bounds.top)==HTTOP && hit(mid,bounds.bottom-1)==HTBOTTOM &&
            hit(bounds.left,bounds.top)==HTTOPLEFT && hit(bounds.right-1,bounds.top)==HTTOPRIGHT &&
            hit(bounds.left,bounds.bottom-1)==HTBOTTOMLEFT && hit(bounds.right-1,bounds.bottom-1)==HTBOTTOMRIGHT,
            "All eight resize handles must remain accessible");
    Require(hit(mid,bar)==HTCAPTION && hit(bounds.right-button/2,bar)==HTCLOSE &&
            hit(bounds.right-3*button/2,bar)==HTMAXBUTTON && hit(bounds.right-5*button/2,bar)==HTMINBUTTON,
            "Title bar control hit test");
    SendMessageW(app.hwnd,WM_SYSCOMMAND,SC_CLOSE,0);
    Require(!IsWindow(app.hwnd),"Restored launcher did not accept the native close command");
  }
}
void SelectionChecks() {
  Fixture fixture;
  const auto ini="\xef\xbb\xbf; keep selected-game fixture\r\n[collection]\r\nconfig_version=1\r\nlanguage=en\r\nlauncher_layout=banner\r\nselected_game=daioujou\r\n[community]\r\nnickname=Baseline\r\n[future]\r\nvalue=untouched\r\n";
  Write(fixture.root/"user-data/config.ini",ini);
  {
    Frame frame(fixture.root);auto& app=frame.app;
    Require(Catalogue()[app.selected].id=="daioujou","Cold GUI did not restore selected ID");
    Require(ControlText(app.hwnd)==L"EVAC PC LABEL v"+Wide(cave::launcher::kProductVersion),"Production launcher caption lacks the product name and version");
    Require(std::string_view(cave::launcher::kProductVersion).find('.')!=std::string_view::npos,"Product version is not a dotted release number");
    const auto scale=float(GetDpiForWindow(app.hwnd))/96;
    App::Window(app.hwnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(int(720*scale),int(520*scale)));
    const auto selected=app.layout.card(app.VisiblePosition().value());
    const auto visible=std::min(selected.bottom,app.layout.footer())-std::max(selected.top,app.layout.header());
    Require(app.layout.columns()>1 && visible>=std::min(selected.bottom-selected.top,app.layout.viewport_height())-1,
            "Legacy banner config did not restore its selected game in the grid");
    Require(app.rows[app.selected].inspection.state=="missing_data","Missing data erased a valid saved selection");
    SetWindowTextW(app.nickname_control,L"Unsaved draft");
    App::Window(app.hwnd,WM_KEYDOWN,VK_LEFT,0);frame.Settle();
    Require(Catalogue()[app.selected].id=="ketsui","Left no longer selects the preceding game");
    App::Window(app.hwnd,WM_KEYDOWN,VK_RIGHT,0);frame.Settle();
    Require(Catalogue()[app.selected].id=="daioujou","Right no longer selects the next game");
    app.Select(2);frame.Settle();
    Require(Ini::Load(ConfigPath(fixture.root)).Get("collection","selected_game")->text=="daioujou","Selecting saved too early instead of at normal close");
    Write(ConfigPath(fixture.root),Ini::ReadText(ConfigPath(fixture.root))+"[editor]\r\nconcurrent=preserved\r\n");
    App::Window(app.hwnd,WM_CLOSE,0,0);
    Require(!IsWindow(app.hwnd),"Normal close did not destroy the GUI");
  }
  const auto saved=Ini::ReadText(ConfigPath(fixture.root));
  const auto settings=Ini::Parse(saved);
  Require(settings.Get("collection","selected_game")->text=="ketsui","Normal close did not remember the selected, unlaunched game");
  Require(settings.Get("community","nickname")->text=="Baseline" && settings.Get("editor","concurrent")->text=="preserved" && saved.starts_with("\xef\xbb\xbf; keep"),
          "Remembering selection overwrote an unsaved form or an editor's latest text");
  Restart(fixture.root,L"en",L"Baseline",L"ketsui");
  {Frame frame(fixture.root);Require(Catalogue()[frame.app.selected].id=="ketsui","Next GUI did not restore the last closed choice");}
  {Frame frame(fixture.root,"esprade");Require(Catalogue()[frame.app.selected].id=="esprade","Explicit GUI choice did not take priority over saved choice");}
  {Frame frame(fixture.root,"guwange");Require(Catalogue()[frame.app.selected].id=="guwange","Explicit GUI choice did not select the seventh title");}
  for(const auto choice:{"removed-game",""}) {
    Write(ConfigPath(fixture.root),std::string("[collection]\nselected_game=")+choice+"\n");
    Frame frame(fixture.root);Require(Catalogue()[frame.app.selected].id=="futari","Unknown or empty saved ID did not use the first supported game");
  }
}
void NicknameWarningChecks() {
  Fixture fixture;Write(fixture.root/"user-data/config.ini","[collection]\nlanguage=en\n[community]\nnickname=Player\n[future]\nx=kept\n");
  Frame frame(fixture.root);auto& app=frame.app;
  const auto before=Ini::ReadText(ConfigPath(fixture.root));
  SetWindowTextW(app.nickname_control,L"友人😀");
  const auto count=nickname_details.size();nickname_responses.push_back(IDCANCEL);
  App::Window(app.hwnd,WM_COMMAND,MAKEWPARAM(kSaveControl,BN_CLICKED),0);
  Require(nickname_details.size()==count+1 && nickname_details.back().find(L"U+1F600")!=std::wstring::npos,"Save did not show missing-character details");
  Require(Ini::ReadText(ConfigPath(fixture.root))==before && app.preferences_dirty && ControlText(app.nickname_control)==L"友人😀","Cancel changed configuration or discarded the nickname draft");
  app.rows[app.selected].inspection.state="ready";
  nickname_responses.push_back(IDCANCEL);app.LaunchSelected();
  Require(!app.busy && !app.child && !app.work && Ini::ReadText(ConfigPath(fixture.root))==before,"Launch bypassed the nickname warning/cancel");
  nickname_responses.push_back(IDYES);
  App::Window(app.hwnd,WM_COMMAND,MAKEWPARAM(kSaveControl,BN_CLICKED),0);frame.Settle();
  Require(ResolveSharedSettings(Ini::Load(ConfigPath(fixture.root))).nickname=="友人😀" && !app.preferences_dirty,"Save anyway replaced the full Unicode nickname");
  Require(Ini::ReadText(ConfigPath(fixture.root)).find("x=kept")!=std::string::npos,"Warning save lost unknown configuration");
  const auto accepted=nickname_details.size();
  SendMessageW(app.fullscreen_control,CB_SETCURSEL,0,0);app.preferences_dirty=true;
  Require(app.SavePreferences() && nickname_details.size()==accepted,"Fullscreen-only edit repeated an accepted nickname warning");
  SetWindowTextW(app.nickname_control,L"Player");
  Require(app.SavePreferences() && nickname_details.size()==accepted,"Supported nickname raised a warning");
  Require(nickname_responses.empty() && unexpected_dialogs==0,"Nickname dialog response was not consumed / unexpected side effect");
}
void NicknameAlignmentChecks() {
  Fixture fixture;Frame frame(fixture.root);auto& app=frame.app;
  const auto edit=app.nickname_control;
  const auto style=GetWindowLongPtrW(edit,GWL_STYLE);
  Require(!(style&ES_MULTILINE) && (style&ES_AUTOHSCROLL),"Nickname must remain a horizontally scrolling single-line edit");
  Require(SendMessageW(edit,EM_GETLIMITTEXT,0,0)==64,"Nickname character limit changed");
  SetWindowTextW(edit,L"Player-友人");SendMessageW(edit,EM_SETSEL,1,4);
  const auto before=Ini::ReadText(ConfigPath(fixture.root));
  for(const auto dpi:{96u,120u,144u,192u}) {
    app.PositionPreferences(dpi);
    RECT rectangle{};GetWindowRect(edit,&rectangle);
    MapWindowPoints(nullptr,app.hwnd,reinterpret_cast<POINT*>(&rectangle),2);
    const auto dc=GetDC(edit);const auto old=SelectObject(dc,app.form_font);
    TEXTMETRICW metrics{};Require(GetTextMetricsW(dc,&metrics)!=FALSE,"Measure native edit font");
    SelectObject(dc,old);ReleaseDC(edit,dc);
    const auto field=app.layout.nickname();const float scale=float(dpi)/96;
    const auto text=SendMessageW(edit,EM_POSFROMCHAR,0,0);
    const auto top=rectangle.top+GET_Y_LPARAM(text),bottom=top+metrics.tmHeight;
    Require(std::abs((top-int(field.top*scale))-(int(field.bottom*scale)-bottom))<=1,
            "Nickname text is not vertically centered at this DPI");
    Require(rectangle.bottom-rectangle.top>=metrics.tmHeight,"Nickname line clips its font height");
    DWORD start{},end{};SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&start),reinterpret_cast<LPARAM>(&end));
    Require(start==1 && end==4 && ControlText(edit)==L"Player-友人","Relayout changed text or selection");
  }
  app.PositionPreferences();
  const auto r=app.layout.nickname();app.Click(r.left+2,r.top+2);
  Require(app.focus==2,"Clicking nickname padding did not select the edit");
  Require(Ini::ReadText(ConfigPath(fixture.root))==before,"Relayout saved the nickname draft");
  SetWindowTextW(edit,L"Player");
  MSG enter{};enter.hwnd=edit;enter.message=WM_KEYDOWN;enter.wParam=VK_RETURN;
  Require(app.Input(enter),"Enter no longer saves the single-line nickname");frame.Settle();
  Require(ResolveSharedSettings(Ini::Load(ConfigPath(fixture.root))).nickname=="Player" && !app.preferences_dirty,
          "Enter did not persist the nickname");
}
void DisplayDropdownChecks() {
  Fixture fixture;
  for(const auto lang:cave::launcher::kLanguageChoices) {
    Frame frame(fixture.root);auto& app=frame.app;
    language=lang;app.PopulateDisplay(ResolveSharedSettings(Ini::Load(ConfigPath(fixture.root))));
    Require((GetWindowLongPtrW(app.fullscreen_control,GWL_STYLE)&CBS_DROPDOWNLIST)==CBS_DROPDOWNLIST,
            "Display selector must be a real accessible keyboard-operable dropdown");
    SetWindowTextW(app.nickname_control,L"Unsaved nickname");
    const auto old_name=ResolveSharedSettings(Ini::Load(ConfigPath(fixture.root))).nickname;
    RECT bounds{};
    Require(GetWindowRect(app.hwnd,&bounds) &&
            SetWindowPos(app.hwnd,nullptr,bounds.left+22,bounds.top+30,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE),
            "Move launcher fixture before opening the resolution list");
    const auto before_open=Ini::ReadText(ConfigPath(fixture.root));
    const auto error_count=unexpected_dialogs;
    const auto old_choice=SendMessageW(app.fullscreen_control,CB_GETCURSEL,0,0);
    SendMessageW(app.fullscreen_control,CB_SETCURSEL,WPARAM(-1),0);
    App::Window(app.hwnd,WM_COMMAND,MAKEWPARAM(kFullscreenControl,CBN_SELCHANGE),0);
    SendMessageW(app.fullscreen_control,CB_SETCURSEL,old_choice,0);
    App::Window(app.hwnd,WM_COMMAND,MAKEWPARAM(kFullscreenControl,CBN_SELCHANGE),0);
    Require(unexpected_dialogs==error_count && Ini::ReadText(ConfigPath(fixture.root))==before_open,
            "Transient or unchanged dropdown selection changed config or opened an error");
    for(size_t index=0;index<app.display_choices.size();++index) {
      SendMessageW(app.fullscreen_control,CB_SETCURSEL,index,0);
      App::Window(app.hwnd,WM_COMMAND,MAKEWPARAM(kFullscreenControl,index%2?CBN_SELCHANGE:CBN_SELENDOK),0);
      const auto settings=ResolveSharedSettings(Ini::Load(ConfigPath(fixture.root)));
      const auto expected=app.display_choices[index];
      Require(settings.fullscreen==expected.fullscreen && settings.window_width==expected.width &&
              settings.window_height==expected.height,"Dropdown change did not immediately persist");
      Require(settings.nickname==old_name && ControlText(app.nickname_control)==L"Unsaved nickname" && app.preferences_dirty,
              "Display selection submitted or discarded the nickname draft");
    }
    {Frame reopened(fixture.root);Require(reopened.app.SelectedDisplay()==app.SelectedDisplay(),"Display selection lost after closing/reopening");}
  }
  const auto before=Ini::ReadText(ConfigPath(fixture.root));
  SaveSharedDisplay(fixture.root,before,{false,1234,696});
  {Frame frame(fixture.root);Require(frame.app.SelectedDisplay()==DisplaySelection{false,1234,696},"Custom INI resolution silently replaced by a preset");}
  {
    Frame frame(fixture.root);auto& app=frame.app;
    const auto choice=app.display_choices[1];
    SendMessageW(app.fullscreen_control,CB_SETCURSEL,1,0);
    App::Window(app.hwnd,WM_COMMAND,MAKEWPARAM(kFullscreenControl,CBN_SELENDOK),0);
    MSG shortcut{};shortcut.hwnd=app.fullscreen_control;shortcut.message=WM_KEYDOWN;shortcut.wParam=VK_F11;
    Require(app.Input(shortcut) && app.BigPicture(),"F11 must work while the display selector still owns keyboard input");
    App::Window(app.hwnd,WM_KEYDOWN,VK_F11,0);
    Require(!app.BigPicture() && app.SelectedDisplay()==choice,"Returning to desktop changed the selected resolution");
    Require(app.display_choices.front().fullscreen && SendMessageW(app.fullscreen_control,CB_GETCOUNT,0,0)==LRESULT(app.display_choices.size()),
            "Fullscreen must remain the first display option after returning to desktop");
    SendMessageW(app.fullscreen_control,CB_SETCURSEL,0,0);
    App::Window(app.hwnd,WM_COMMAND,MAKEWPARAM(kFullscreenControl,CBN_SELENDOK),0);
    const auto saved=ResolveSharedSettings(Ini::Load(ConfigPath(fixture.root)));
    Require(saved.fullscreen && saved.window_width==choice.width && saved.window_height==choice.height,
            "Entering fullscreen restored an earlier window resolution");
  }
}
void GameLibraryChecks() {
  using cave::launcher::GameLibrary;
  const GameLibrary defaults(Ini::Parse(""));
  Require(GameLibrary::Encode(defaults.visible)==
          "futari,espgaluda2,sdoj,guwange,ketsui,daioujou,esprade,feveron,garegga,espgaluda,ibara,daioujou-ps2,rtype-final,donpachi,dodonpachi,esprade-arcade",
          "The default launcher order must start with Futari and group games by platform");
  Require(GameLibrary::Encode(GameLibrary(Ini::Parse("[collection]\ngame_order=ketsui,espgaluda2\n")).order)==
          "ketsui,espgaluda2,futari,sdoj,guwange,daioujou,esprade,feveron,garegga,espgaluda,ibara,daioujou-ps2,rtype-final,donpachi,dodonpachi,esprade-arcade",
          "An existing custom prefix must take precedence over the default order");
  Fixture fixture;
  Write(ConfigPath(fixture.root),"[collection]\ncheck_for_updates=false\ngame_order=futari,espgaluda2,ketsui\n");
  const auto drag=[](App& app,size_t from,size_t to) {
    const auto point=[&](size_t position) {
      const auto card=app.layout.card(position);
      const auto scale=float(GetDpiForWindow(app.hwnd))/96;
      return MAKELPARAM(int((card.left+30)*scale),int((card.top+30)*scale));
    };
    App::Window(app.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,point(from));
    Require(!app.DragPreview(),"A click began a drag before the pointer moved");
    const auto start=app.card_press->origin;
    const auto same_card=MAKELPARAM(start.x+20,start.y+12);
    App::Window(app.hwnd,WM_MOUSEMOVE,MK_LBUTTON,same_card);
    const auto first=app.DragPreview();
    Require(first.has_value(),"Moving within the source card did not show a drag preview");
    paint_requests.clear();
    App::Window(app.hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(start.x+25,start.y+16));
    const auto moved=app.DragPreview();
    const auto scale=float(GetDpiForWindow(app.hwnd))/96;
    Require(moved && std::abs(moved->rectangle.left-first->rectangle.left-5/scale)<.01f &&
            std::abs(moved->rectangle.top-first->rectangle.top-4/scale)<.01f,
            "The moving card did not preserve its pointer offset at this DPI");
    Require(std::ranges::any_of(paint_requests,[&](const auto& request){return request.window==app.hwnd;}),
            "Dragging within one card did not request a repaint");
    App::Window(app.hwnd,WM_MOUSEMOVE,MK_LBUTTON,point(to));
    Require(app.DragPreview() && app.DragPreview()->insertion,"Dragging to a new slot has no insertion marker");
    App::Window(app.hwnd,WM_LBUTTONUP,0,point(to));
    Require(!app.DragPreview(),"Drop left a floating card behind");
  };
  {
    Frame frame(fixture.root);auto& app=frame.app;
    app.layout.width=1080;app.layout.height=900;
    drag(app,0,2);
    Require(app.library.order[0]==1 && app.library.order[1]==2 && app.library.order[2]==0,
            "Dragging a cover did not move the game to the drop position");
    Require(app.selected==0,"Dragging changed the selected game");
    app.rows[0].inspection.state="ready";
    app.ToggleGameHidden(0);frame.Settle();
    Require(app.library.Hidden(0) && app.selected==1 && app.layout.game_count+1==LauncherCatalogue().size(),
            "Hiding the selected installed game did not choose a visible game");
    app.ToggleGameHidden(2);
    Require(app.library.Hidden(2) && app.layout.game_count+2==LauncherCatalogue().size(),
            "A game without data could not be hidden");
    frame.Click(app.layout.hidden_games());
    Require(app.library.show_hidden && app.layout.game_count==LauncherCatalogue().size(),"Eye button did not reveal hidden games");
    app.ToggleGameHidden(2);
    Require(!app.library.Hidden(2),"A revealed game could not be restored");
  }
  {
    const auto before=Ini::ReadText(ConfigPath(fixture.root));
    const std::array edits{IniEdit{"collection","launcher_layout","banner"}};
    UpdateConfig(fixture.root,before,edits);
    Frame frame(fixture.root);auto& app=frame.app;
    app.layout.width=1080;app.layout.height=900;
    Require(app.layout.columns()>1 && app.library.order[2]==0 && app.library.Hidden(0) &&
            !app.library.show_hidden && app.library.visible[0]==1 && app.library.visible[1]==2,
            "A legacy banner config lost its game order or hidden games in the grid");
    drag(app,1,0);
    App::Window(app.hwnd,WM_KEYDOWN,VK_HOME,0);frame.Settle();
    Require(app.library.visible.front()==2 && app.selected==2,"Grid reordering did not update keyboard navigation");
    auto next=app.library;
    for(const auto game:next.order)next.SetHidden(game,true);
    app.SaveLibrary(std::move(next),false);
    Require(app.library.visible.empty() && app.layout.game_count==0 && app.layout.content_height()==0,
            "Hiding all games left cards or scrolling in the empty library");
    MSG tab{};
    tab.hwnd=app.hwnd;tab.message=WM_KEYDOWN;tab.wParam=VK_TAB;
    app.focus=5;SetFocus(app.hwnd);
    Require(app.Input(tab) && app.focus==9,"Tab should skip game-specific actions in an empty library");
    App::Window(app.hwnd,WM_KEYDOWN,VK_DOWN,0);
    frame.Click(app.layout.hidden_games());
    Require(app.library.show_hidden && app.layout.game_count==LauncherCatalogue().size(),"The eye button could not restore an empty library view");
  }
}
void ExternalLauncherControlsChecks() {
  SdojControllers pads;
  Require(pads.Backend()=="sdl","An empty controller list should allow SDL hotplug");
  pads.AddXInput(true);
  pads.AddHid(L"HID#VID_045E&PID_028E&IG_00#1");
  Require(pads.Backend()=="xinput","An XInput pad was counted twice");
  pads.AddXInput(true);
  pads.AddHid(L"HID#VID_045E&PID_028E&IG_00#2");
  Require(pads.Backend()=="xinput","Two XInput pads did not select XInput");
  auto stick=pads;
  stick.AddXInput(false);
  Require(stick.Backend()=="sdl","Arcade stick subtype did not select SDL");
  auto mixed=pads;
  mixed.AddHid(L"HID#VID_1234&PID_0001#3");
  Require(mixed.Backend()=="sdl","A mixed HID and XInput set lost the HID pad");
  pads.AddHid(L"HID#VID_045E&PID_028E&IG_00#3");
  Require(pads.Backend()=="sdl","An unaccounted-for HID device should keep SDL");
  Fixture fixture;
  _putenv_s("REX_INPUT_BACKEND","");
  Write(ConfigPath(fixture.root),"[collection]\ncheck_for_updates=false\n[keyboard_p2]\nsouth=B\nright=none\n");
  Write(cave::launcher::SdojRecompExecutable(fixture.root),"");
  const auto launch=cave::launcher::PrepareSdojRecomp(fixture.root,Ini::Load(ConfigPath(fixture.root)),{},96);
  _putenv_s("REX_RESOLUTION_SCALE","");
  _putenv_s("REX_DRAW_RESOLUTION_SCALE_X","");
  _putenv_s("REX_DRAW_RESOLUTION_SCALE_Y","");
  {
    short lx=2000,ly=-10000,rx=0,ry=0;
    cave::ShiftDirections<short>(1|4,true,0,-32768,32767,lx,ly,rx,ry);
    Require(!lx && !ly && rx==-32768 && ry==32767,"Xbox shifted diagonal");
  }
  static_assert(cave::launcher::SdojAutoScale(1920,1080)==1 &&
                cave::launcher::SdojAutoScale(2560,1440)==2 &&
                cave::launcher::SdojAutoScale(3840,2160)==3);
  for(const auto dpi:{96u,144u,192u}) {
    const auto fullscreen=cave::launcher::PrepareSdojRecomp(fixture.root,
      Ini::Parse("[display]\nfullscreen=true\nwindow_width=1280\nwindow_height=720\n"),{},dpi,"default",{3840,2160});
    Require(fullscreen.request_windows_dpi_awareness &&
            fullscreen.compatibility_executable.empty() && fullscreen.compatibility_arguments.empty() &&
            std::ranges::count(fullscreen.arguments,L"--resolution_scale=3")==0 &&
            std::ranges::count(fullscreen.arguments,L"--window_width=3840")==1 &&
            std::ranges::count(fullscreen.arguments,L"--window_height=2160")==1,"Native fullscreen size");
  }
  const auto windowed=cave::launcher::PrepareSdojRecomp(fixture.root,
    Ini::Parse("[display]\nfullscreen=false\nwindow_width=1280\nwindow_height=720\n"),{},144,"default",{3840,2160});
  Require(std::ranges::count(windowed.arguments,L"--window_width=853")==1 &&
          std::ranges::count(windowed.arguments,L"--window_height=480")==1 &&
          windowed.compatibility_arguments.empty() && std::ranges::count(windowed.arguments,L"--resolution_scale=3")==0,"Windowed DPI size");
  _putenv_s("REX_RESOLUTION_SCALE","1");
  const auto manual=cave::launcher::PrepareSdojRecomp(fixture.root,
    Ini::Parse("[display]\nfullscreen=true\n"),{},144,"default",{3840,2160});
  Require(manual.compatibility_arguments.empty() && std::ranges::count(manual.arguments,L"--resolution_scale=3")==0,"Preserve explicit render scale");
  _putenv_s("REX_RESOLUTION_SCALE","");
  const auto original=fixture.root/"user-data/sdoj/default";
  const auto save=fs::path("1234567890ABCDEF/435A07E7/00000001/SYSTEM.DAT/SYSTEM.DAT");
  Write(original/save,"original");
  Write(original/".profile.lock","lock");
  const auto sharedIni=Ini::Parse("[game.sdoj]\nshared_save_copy=true\n");
  const auto sharedLaunch=cave::launcher::PrepareSdojRecomp(fixture.root,sharedIni,{},96);
  const auto copy=sharedLaunch.paths.profile;
  Require(copy!=launch.paths.profile && Ini::ReadText(copy/save)=="original" && !fs::exists(copy/".profile.lock") &&
          std::ranges::count(sharedLaunch.arguments,L"--user_data_root="+copy.native())==1,"Shared profile seeding");
  Write(copy/save,"new");
  Require(LaunchProfile(fixture.root,sharedIni,FindGame("sdoj"),"default",{})=="evac-eandis-v1" &&
          LaunchProfile(fixture.root,sharedIni,FindGame("sdoj"),"custom",{})=="custom" &&
          Ini::ReadText(copy/save)=="new" && Ini::ReadText(original/save)=="original","Profile isolation");
  const auto is_backend=[](const auto& a){return a.starts_with(L"--input_backend=");};
  Require(std::ranges::count_if(launch.arguments,is_backend)==1 &&
          (std::ranges::count(launch.arguments,L"--input_backend=xinput") ||
           std::ranges::count(launch.arguments,L"--input_backend=sdl")),
          "Automatic input should supply exactly one supported backend");
  const auto toml=launch.executable.parent_path()/"saidaioujou_recomp_tu1.toml";
  Write(toml,"[input]\nbackend=\"sdl\"\n");
  for(const auto backend:{"auto","unknown","sdl","xinput"}) {
    const auto config=Ini::Parse(std::string("[game.sdoj]\neandis_input_backend=")+backend+"\n");
    const auto spec=PrepareSdojRecomp(fixture.root,config,{},96);
    if(std::string_view(backend)=="auto" || std::string_view(backend)=="unknown") {
      Require(std::ranges::none_of(spec.arguments,is_backend),"Automatic input replaced eandis settings");
      continue;
    }
    const auto expected=std::string_view(backend)=="xinput"?L"--input_backend=xinput":L"--input_backend=sdl";
    Require(std::ranges::count(spec.arguments,expected)==1 &&
            std::ranges::count_if(spec.arguments,is_backend)==1,
            "External controller backend override was ignored or duplicated");
  }
  Require(Ini::ReadText(toml)=="[input]\nbackend=\"sdl\"\n","Overriding a backend changed the eandis config");
  fs::remove(toml);
  Require(std::ranges::find(launch.arguments,L"--keyboard_p2_shot=B")!=launch.arguments.end() &&
          std::ranges::find(launch.arguments,L"--keyboard_p2_right=")!=launch.arguments.end() &&
          std::ranges::none_of(launch.arguments,[](const auto& arg){return arg.starts_with(L"--keyboard_p2_left=");}),
          "External P2 overrides must preserve unconfigured upstream bindings");
  {
    Frame frame(fixture.root,"futari");auto& app=frame.app;
    app.layout.width=880;app.layout.height=900;app.layout.scroll=0;
    const auto game=std::ranges::find_if(app.library.visible,[](size_t index){return Catalogue()[index].id=="sdoj";});
    Require(game!=app.library.visible.end(),"The SDOJ switch card is missing");
    const auto position=size_t(game-app.library.visible.begin());
    const auto center=[&](ViewRect bounds) {
      const auto scale=float(GetDpiForWindow(app.hwnd))/96;
      return MAKELPARAM(int((bounds.left+bounds.right)/2*scale),int((bounds.top+bounds.bottom)/2*scale));
    };
    const auto press=[&](ViewRect bounds,ExternalHit hit) {
      const auto point=center(bounds);
      App::Window(app.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,point);
      Require(!app.card_press && app.external_pressed==hit,"The external control was treated as a card drag");
      return point;
    };
    const auto click=[&](int choice,ExternalControl entry=ExternalControl::Details) {
      const auto card=app.layout.card(position);
      const auto point=press(entry==ExternalControl::Version?LayoutVersion(card):LayoutDetails(card),{entry,{},*game});
      bool seen=false;
      QTimer::singleShot(60,[&] {
        auto* dialog=app.renderer.pageView;
        if(!dialog)return;
        seen=dialog->objectName()=="gamePage" && !(GetWindowLongPtrW(app.nickname_control,GWL_STYLE)&WS_VISIBLE)
             && !(GetWindowLongPtrW(app.fullscreen_control,GWL_STYLE)&WS_VISIBLE)
             && !(GetWindowLongPtrW(app.save_control,GWL_STYLE)&WS_VISIBLE);
        if(entry==ExternalControl::Version) {
          auto* fold=dialog->findChild<QPushButton*>("foldVersions");
          seen=seen && fold && fold->isChecked();
        }
        if(choice)for(auto* button:dialog->findChildren<QAbstractButton*>())
          if(button->property("versionAction").toInt()==choice && button->isEnabled()){button->click();return;}
        dialog->reject();
      });
      App::Window(app.hwnd,WM_LBUTTONUP,0,point);
      Require(seen,"Details must cover the native desktop controls");
      for(auto control:{app.nickname_control,app.save_control})
        Require(GetWindowLongPtrW(control,GWL_STYLE)&WS_VISIBLE,"Returning must restore desktop controls");
      Require(Catalogue()[app.selected].id=="futari","Toggling eandis changed the selected game");
    };
    const auto click_link=[&](ViewRect bounds,ExternalHit hit) {
      const auto opens=opened_paths.size();
      const auto selected=app.selected;
      const auto point=press(bounds,hit);
      Require(opened_paths.size()==opens,"The project link opened during mouse down");
      App::Window(app.hwnd,WM_LBUTTONUP,0,point);
      Require(opened_paths.size()==opens+1 && opened_paths.back()==fs::path(hit.url),
              "The link did not open its own project page");
      Require(app.selected==selected,"Clicking a project link changed the selected game");
    };
    const auto keyboard_link=[&](std::wstring_view project) {
      const auto opens=opened_paths.size();
      app.focus=15;SetFocus(app.hwnd);
      MSG tab{};
      tab.hwnd=app.hwnd;tab.message=WM_KEYDOWN;tab.wParam=VK_TAB;
      Require(app.Input(tab) && app.focus==kProjectLinkFocus,"The footer link is missing from Tab navigation");
      App::Window(app.hwnd,WM_KEYDOWN,VK_RETURN,0);
      Require(opened_paths.size()==opens+1 && opened_paths.back()==fs::path(project),"Enter did not activate the footer link");
    };
    click(0);
    Require(!app.sdoj_external,"Dismissing the version menu changed the runtime");
    const auto label=LayoutVersion(app.layout.card(0));
    Require(CardControlAt(app.selected,app.rows[app.selected],false,app.layout.card(0),label.left+3,label.top+3).control
            ==ExternalControl::None,"A single Windows build should not offer a version switch");
    click(0,ExternalControl::Version);
    Require(!app.sdoj_external,"Opening the version picker changed the active version");
    click(2,ExternalControl::Version);
    Require(app.sdoj_external && ReadSdojRecomp(Ini::Load(ConfigPath(fixture.root))) &&
            VersionName(Catalogue()[*game],app.rows[*game],true)==L"eandis","Version was not saved");
    click(2);
    Require(app.sdoj_external,"Choosing the active version toggled it");
    click(1,ExternalControl::Version);
    Require(!app.sdoj_external && !ReadSdojRecomp(Ini::Load(ConfigPath(fixture.root))),"EVAC was not restored");
    const auto icon=LayoutProjectIcon(app.layout.card(position));
    Require(CardProject(Catalogue()[*game],app.rows[*game],app.sdoj_external).empty() &&
            CardControlAt(*game,app.rows[*game],false,app.layout.card(position),icon.left+4,icon.top+4).control==ExternalControl::None,
            "EVAC must have no external icon or invisible link after switching back");
    click(2);
    Require(app.SelectedProjectUrl().empty(),"The footer link leaked onto another game");
    const std::wstring_view sdoj_project=cave::launcher::kSdojRecompProject;
    click_link(LayoutProjectIcon(app.layout.card(position)),{ExternalControl::ProjectIcon,sdoj_project,*game});
    app.Select(*game,false);
    Require(app.SelectedProjectUrl()==sdoj_project,"The active eandis game did not expose its own footer link");
    app.rows[*game].inspection.state="missing_runtime";
    app.focus=7;SetFocus(app.hwnd);
    MSG tab{};
    tab.hwnd=app.hwnd;tab.message=WM_KEYDOWN;tab.wParam=VK_TAB;
    Require(app.Input(tab) && app.focus==8,"Tab skipped the enabled eandis launch button");
    click_link(app.layout.project_link(sdoj_project),{ExternalControl::ProjectLink,sdoj_project});
    keyboard_link(sdoj_project);

    const auto donpachi=std::ranges::find_if(app.library.visible,[](size_t index){return LauncherCatalogue()[index].id=="donpachi";});
    Require(donpachi!=app.library.visible.end(),"The DonPachi card is missing");
    const std::wstring_view donpachi_project=FindArcadeRecomp("donpachi")->project;
    app.Select(*donpachi,false);
    Require(ArcadeNeedsSetup(app.rows[*donpachi].inspection) && app.SelectedProjectUrl()==donpachi_project,
            "The DonPachi project link must be available before installation");
    Require(IsWindowEnabled(app.fullscreen_control) && app.display_choices.size()==2 && app.display_choices[0].fullscreen,
            "DonPachi must be selectable in both its display modes");
    click_link(LayoutProjectIcon(app.layout.card(*app.VisiblePosition())),{ExternalControl::ProjectIcon,donpachi_project,*donpachi});
    Require(VersionName(LauncherCatalogue()[*donpachi],app.rows[*donpachi],false)==L"CapsLock4284",
            "Single-provider card must expose installation and show its author");
    click_link(app.layout.project_link(donpachi_project),{ExternalControl::ProjectLink,donpachi_project});
    keyboard_link(donpachi_project);

    Write(DataChild(fixture.root,FindArcadeRecomp("donpachi")->game.executable),"fixture engine");
    Write(fixture.root/"game-data/donpachi/donpachi.zip","fixture ROM");
    SendMessageW(app.fullscreen_control,CB_SETCURSEL,0,0);app.DisplayChanged();
    const auto arcade_ini=Ini::Load(ConfigPath(fixture.root));
    const auto arcade=cave::launcher::PrepareArcadeRecomp(*FindArcadeRecomp("donpachi"),fixture.root,arcade_ini,"fullscreen-check");
    const auto arcade_display=ResolveSharedSettings(arcade_ini);
    Require(arcade_display.fullscreen,"DonPachi fullscreen preference did not save");
    cave::launcher::SetArcadeFullscreen(arcade,arcade_display.fullscreen);
    Require(Ini::Load(arcade.configuration).Get("window","fullscreen")->text=="true","First launch did not create fullscreen settings");
    Write(arcade.configuration,"[window]\r\nscale = 3\r\nfullscreen = true\r\nfullscreen_type = exclusive\r\n[video]\r\nrenderer = direct3d12\r\n");
    SendMessageW(app.fullscreen_control,CB_SETCURSEL,1,0);app.DisplayChanged();
    cave::launcher::SetArcadeFullscreen(arcade,ResolveSharedSettings(Ini::Load(ConfigPath(fixture.root))).fullscreen);
    Require(Ini::ReadText(arcade.configuration)=="[window]\r\nscale = 3\r\nfullscreen = false\r\nfullscreen_type = exclusive\r\n[video]\r\nrenderer = direct3d12\r\n",
            "Changing DonPachi display mode altered upstream settings");
    const auto& esp = *FindArcadeRecomp("esprade-arcade");
    const auto engine = DataChild(fixture.root,esp.game.executable);
    Write(engine,"fixture");
    Write(fixture.root/"game-data/esprade/esprade.zip","PS4 data");
    Require(InspectArcadeRecomp(esp,fixture.root,arcade_ini.DataDirectory(esp.game)).state=="arcade_rom_missing",
            "Arcade must not use the PS4 folder");
    Write(fixture.root/"game-data/esprade-arcade/espradej.zip","Japan");
    auto regional=PrepareArcadeRecomp(esp,fixture.root,arcade_ini,"default");
    Require(Ini::Load(regional.configuration).Get("game","version")->text=="japan" &&
            regional.arguments.front()==L"--rom","Japanese ESP Ra.De. was not selected");
    Write(fixture.root/"game-data/esprade-arcade/esprade.zip","World");
    regional=PrepareArcadeRecomp(esp,fixture.root,arcade_ini,"default");
    Require(Ini::Load(regional.configuration).Get("game","version")->text=="world" &&
            regional.arguments.front()==L"--rom","World ESP Ra.De. was not selected");
    regional=PrepareArcadeRecomp(esp,fixture.root,arcade_ini,"default");
    Require(regional.arguments.front()==L"--settings","ESP Ra.De. should reuse cached data");
    Write(engine.parent_path()/"esprade_jpn.dat","Japan");
    regional=PrepareArcadeRecomp(esp,fixture.root,arcade_ini,"cached",fixture.root/"empty-roms");
    Require(Ini::Load(regional.configuration).Get("game","version")->text=="japan","Cached ESP Ra.De. region failed");
    const auto& ddp = *FindArcadeRecomp("dodonpachi");
    const auto ddp_engine = DataChild(fixture.root, ddp.game.executable);
    Write(ddp_engine, "fixture engine");
    Write(ddp_engine.parent_path() / "ddonpach_jpn.dat", "prepared Japan");
    const auto ddp_launch = PrepareArcadeRecomp(ddp, fixture.root, arcade_ini, "japan-only");
    Require(Ini::Load(ddp_launch.configuration).Get("game", "version")->text == "japan",
            "An installation containing only the Japanese DAT must select Japan");
    const auto archives = fixture.root / "ROM sets";
    const auto don_zip = archives / "DonPachi.ZIP";
    Write(don_zip,"fixture ROM");
    const auto& don = *FindArcadeRecomp("donpachi");
    SetDataDirectory(fixture.root,don.game,don_zip);
    const auto saved_data=Ini::Load(ConfigPath(fixture.root));
    const auto selected_zip=PrepareArcadeRecomp(don,fixture.root,saved_data,"practice");
    Require(Resolve(selected_zip.executable.parent_path(),selected_zip.arguments.at(2))==don_zip &&
            selected_zip.configuration==fixture.root/"user-data/donpachi/practice/donpachi.ini",
            "DonPachi must keep the selected ROM and save profile");
    const auto direct_zip=PrepareArcadeRecomp(don,fixture.root,arcade_ini,"player-2",don_zip.lexically_relative(fixture.root));
    Require(Resolve(direct_zip.executable.parent_path(),direct_zip.arguments.at(2))==don_zip &&
            direct_zip.paths.profile==fixture.root/"user-data/donpachi/player-2",
            "A root-relative ROM override must work independently of the saved data path");
    const auto arcade_working_dir=selected_zip.executable.parent_path();
    Require(Resolve(arcade_working_dir,selected_zip.arguments.at(4))==selected_zip.configuration &&
            Resolve(arcade_working_dir,selected_zip.arguments.at(6))==selected_zip.paths.profile/"donpachi.eeprom",
            "DonPachi saves must stay in the selected profile");
    const auto unicode_zip=fixture.directory/FromUtf8("外部 游戏")/"donpachi.zip";
    Write(unicode_zip,"outside");
    const auto external_zip=PrepareArcadeRecomp(don,fixture.root,arcade_ini,"practice",unicode_zip);
    for(const auto& arg:external_zip.arguments)
      Require(std::ranges::all_of(arg,[](wchar_t c){return c<128;}),"DonPachi cannot open non-ASCII arguments");
    const auto prepared=Resolve(arcade_working_dir,external_zip.arguments.at(2));
    Require(Within(prepared,external_zip.paths.prepared) && Ini::ReadText(prepared)=="outside",
            "DonPachi must receive the selected external ROM");
    Write(unicode_zip,"updated");
    const auto updated_zip=PrepareArcadeRecomp(don,fixture.root,arcade_ini,"practice",unicode_zip);
    Require(Ini::ReadText(Resolve(arcade_working_dir,updated_zip.arguments.at(2)))=="updated" && Ini::ReadText(unicode_zip)=="updated",
            "Replaced DonPachi ROM must refresh the prepared copy");
    const auto world = archives / "ddonpach.zip";
    const auto japan = archives / "ddonpachj.zip";
    const auto seven_zip = archives / "ddonpachj.7z";
    Write(world, "World"); Write(japan, "Japan"); Write(seven_zip, "Unsupported");
    Require(cave::launcher::FindArcadeZip(ddp.game.id,archives) == world, "Prefer the parent ZIP when given a directory");
    Require(InspectArcadeRecomp(ddp, fixture.root, seven_zip).state == "arcade_rom_missing",
            "A selected 7z cannot be imported even with a cached DAT");
    const auto imported = PrepareArcadeRecomp(ddp, fixture.root, arcade_ini, "zip", japan);
    Require(imported.arguments.at(0) == L"--rom" && Resolve(imported.executable.parent_path(),imported.arguments.at(1)) == japan &&
            Ini::Load(imported.configuration).Get("game", "version")->text == "japan",
            "Pass the selected Japanese ZIP directly to upstream");
    const auto merged = PrepareArcadeRecomp(ddp, fixture.root, arcade_ini, "zip", world);
    Require(Resolve(merged.executable.parent_path(),merged.arguments.at(1)) == world, "Changing ZIP requests a fresh upstream import");
    Write(merged.configuration, "[files]\nrom = " + Utf8(world) + "\n[game]\nversion = japan\n");
    const auto repeat = PrepareArcadeRecomp(ddp, fixture.root, arcade_ini, "zip", world);
    Require(repeat.arguments.front() == L"--settings" &&
            Ini::Load(repeat.configuration).Get("game", "version")->text == "japan",
            "Keep the game's selected region and reuse its DAT on the next launch");
    const auto external_japan=unicode_zip.parent_path()/"ddonpachj.zip";
    Write(external_japan,"Japanese ROM");
    const auto prepared_japan=PrepareArcadeRecomp(ddp,fixture.root,arcade_ini,"zip",external_japan);
    const auto argument=prepared_japan.arguments.at(1);
    Require(prepared_japan.arguments.front()==L"--rom" && Ini::ReadText(Resolve(prepared_japan.executable.parent_path(),argument))=="Japanese ROM" &&
            Ini::Load(prepared_japan.configuration).Get("files","rom")->text==Utf8(fs::path(argument)),
            "DoDonPachi must read the selected external ZIP on the first and subsequent launches");
    const auto cached_japan=PrepareArcadeRecomp(ddp,fixture.root,arcade_ini,"zip",external_japan);
    Require(cached_japan.arguments.front()==L"--settings" &&
            Ini::Load(cached_japan.configuration).Get("game","version")->text=="japan",
            "Reusing a Japanese ZIP from an external directory must preserve its region");
    app.Select(*game,false);
    Require(app.display_choices.size()>2,"Returning to an integrated game lost its window presets");
  }
  Frame reopened(fixture.root);
  Require(reopened.app.sdoj_external,"Reopening the launcher did not restore the eandis switch");
}
void DragCancelChecks() {
  Fixture fixture;Frame frame(fixture.root);auto& app=frame.app;
  app.layout.width=1080;app.layout.height=900;app.layout.scroll=0;
  const auto scale=float(GetDpiForWindow(app.hwnd))/96;
  const auto source=app.layout.card(0),destination=app.layout.card(1);
  const auto at=[&](ViewRect r){return MAKELPARAM(int((r.left+30)*scale),int((r.top+30)*scale));};
  const auto saved=Ini::ReadText(ConfigPath(fixture.root));
  const auto selected=app.selected;
  for(const auto cancel:{WM_CANCELMODE,WM_CAPTURECHANGED,WM_KEYDOWN}) {
    App::Window(app.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,at(source));
    App::Window(app.hwnd,WM_MOUSEMOVE,MK_LBUTTON,at(destination));
    App::Window(app.hwnd,cancel,cancel==WM_KEYDOWN?VK_ESCAPE:0,0);
    Require(!app.card_press && !app.DragPreview(),"Cancelled drag kept its floating card");
    App::Window(app.hwnd,WM_LBUTTONUP,0,at(destination));
    Require(app.selected==selected && Ini::ReadText(ConfigPath(fixture.root))==saved,
            "Cancelling a drag changed selection or saved order");
  }
  App::Window(app.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,at(source));
  App::Window(app.hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(-20,-20));
  Require(app.DragPreview() && !app.DragPreview()->insertion,"Outside drop has an insertion target");
  App::Window(app.hwnd,WM_LBUTTONUP,0,MAKELPARAM(-20,-20));
  Require(!app.card_press && Ini::ReadText(ConfigPath(fixture.root))==saved,"Outside drop changed saved order");
  Require(app.DropGameAt(destination.left-2,destination.top+30)==app.library.visible[1],
          "Card gap is not a valid nearby drop target");
}
void PreferenceRepaintChecks() {
  Fixture fixture;Frame frame(fixture.root);auto& app=frame.app;
  Require(GetWindowLongPtrW(app.hwnd,GWL_STYLE)&WS_CLIPCHILDREN,"Parent painting must clip native preference controls");
  // Hidden fixtures are not shown, so explicitly deliver the client-size event.
  RECT client{};GetClientRect(app.hwnd,&client);
  App::Window(app.hwnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(client.right,client.bottom));
  const auto scale=float(GetDpiForWindow(app.hwnd))/96;
  for(bool hover:{false,true}) {
    // Hidden HWNDs need not retain an update region. Observe the production
    // invalidation request instead, while still forwarding it to User32.
    paint_requests.clear();
    if(hover) {
      const auto card=app.layout.card(1);
      const auto top=std::max(card.top,app.layout.header());
      const auto bottom=std::min(card.bottom,app.layout.footer());
      Require(bottom>top,"Hover fixture card is outside the viewport");
      App::Window(app.hwnd,WM_MOUSEMOVE,0,MAKELPARAM(int((card.left+20)*scale),int((top+bottom)/2*scale)));
      Require(app.hover==1,"Hover fixture did not reach its visible game card");
    }
    else app.Scroll(90);
    unsigned parent_requests{};
    for(const auto& request:paint_requests) {
      if(request.window!=app.hwnd)continue;
      ++parent_requests;
      Require(!request.whole && !request.erase &&
              request.area.top>=std::floor((app.layout.header()-2)*scale) &&
              request.area.bottom<=std::ceil(app.layout.footer()*scale),
              "Scroll/hover repaint reaches native nickname/fullscreen controls");
    }
    Require(parent_requests>0,"Game-list interaction did not request a repaint");
  }
  Require(unexpected_dialogs==0,"Repaint checks opened a dialog");
}
void FooterHoverChecks() {
  Fixture fixture;Frame frame(fixture.root);auto& app=frame.app;
  RECT client{};GetClientRect(app.hwnd,&client);
  App::Window(app.hwnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(client.right,client.bottom));
  const auto scale=float(GetDpiForWindow(app.hwnd))/96;
  const auto move=[&](int slot) {
    const auto r=app.layout.focus_button(slot);
    App::Window(app.hwnd,WM_MOUSEMOVE,0,MAKELPARAM(int((r.left+r.right)/2*scale),int((r.top+r.bottom)/2*scale)));
  };
  const auto check_repaint=[&](size_t index,int slot) {
    const auto r=slot==-1?app.layout.theme_hint():app.layout.focus_button(slot);
    const auto& request=paint_requests.at(index);
    Require(request.window==app.hwnd && !request.whole && !request.erase &&
            request.area.left==LONG(std::floor(r.left*scale))-1 && request.area.top==LONG(std::floor(r.top*scale))-1 &&
            request.area.right==LONG(std::ceil(r.right*scale))+1 && request.area.bottom==LONG(std::ceil(r.bottom*scale))+1,
            "Hover repainted outside its button or hint");
  };
  app.focus=5;
  paint_requests.clear();
  move(4);
  Require(app.button_hover==4 && paint_requests.size()==2,"Entering a toolbar button did not update its hint");
  check_repaint(0,4);
  check_repaint(1,-1);
  move(4);
  Require(paint_requests.size()==2,"Moving inside the same button repainted it");
  for(int slot:{10,kSideFocus,14,kThemeFocus,9,8}) {
    const auto previous=app.button_hover;
    paint_requests.clear();
    move(slot);
    Require(app.button_hover==slot && paint_requests.size()==3,"Moving between toolbar buttons did not update the hint");
    check_repaint(0,previous);
    check_repaint(1,slot);
    check_repaint(2,-1);
  }
  paint_requests.clear();
  App::Window(app.hwnd,WM_MOUSELEAVE,0,0);
  Require(app.button_hover==-1 && app.focus==5 && paint_requests.size()==1,"Leaving the window did not clear hover independently of keyboard focus");
  check_repaint(0,8);

  app.layout={1080,900,0};
  auto& inspection=app.rows[app.selected].inspection;
  inspection.state="ready";inspection.data_state=DataState::Verified;
  QImage bitmap(1080,900,QImage::Format_RGB32);
  const auto pixel=[&](int slot,int hovered,bool busy) {
    QPainter canvas(&bitmap);
    app.renderer.Draw(canvas,app.layout,app.rows,app.selected,-1,busy,L"",{},false,0,{},&app.library,false,nullptr,hovered);
    canvas.end();
    const auto r=app.layout.focus_button(slot);
    return bitmap.pixel(int(r.left)+9,int(r.top)+6);
  };
  Require(pixel(4,-1,false)!=pixel(4,4,false),"Hovered secondary button did not change color");
  Require(pixel(8,-1,false)!=pixel(8,8,false),"Hovered launch button did not change color");
  Require(pixel(8,-1,true)==pixel(8,8,true),"Disabled launch button changed color on hover");
}
void InputBindingChecks() {
  using namespace cave::launcher::controls;
  const PadSnapshot idle{{0,0},{0,0},{0}},pressed{{0,1},{0,0},{0}},hat{{0,0},{0,0},{8}},axis{{0,0},{-23000,0},{0}};
  Require(CapturePad(idle,pressed,idle,false,false)=="b1" && CapturePad(pressed,pressed,idle,false,false).empty(),
          "Controller capture must accept new button presses, not buttons already held");
  Require(CapturePad(idle,hat,idle,false,false)=="h0.8" && PadSourceActive("h0.8",hat,false),"Arcade stick hat capture failed");
  Require(CapturePad(idle,axis,idle,false,false)=="-a0" && CapturePad(idle,axis,idle,true,false)=="a0~" &&
          PadSourceActive("-a0",axis,false),"Controller axis polarity was lost");
  const PadSnapshot opposite{{},{23000,-21000},{}},reverse{{},{-23000,21000},{}};
  Require(StickDirection("a0",opposite)==1 && StickDirection("a1",opposite)==-1 &&
          StickDirection("a0",reverse)==-1 && StickDirection("a1",reverse)==1 &&
          StickDirection("a0~",reverse)==1 && !StickDirection("a1",idle),"Stick polarity and inversion");
  Require(cave::ResolveSharedSettings(cave::Ini::Parse("[shortcuts]\nstick_shift=l3\n")).stick_shift==1,
          "Modifier must load without writing a new key to legacy gamepad settings");
  const auto guideConfig=cave::Ini::Parse("[shortcuts]\nxbox_guide = G\n[game.sdoj.shortcuts]\nxbox_guide = none\n");
  Require(cave::XboxGuideBinding(cave::Ini::Parse("")).keys.at(0)==121 &&
          cave::XboxGuideBinding(guideConfig,"futari").keys.at(0)=='G' &&
          cave::XboxGuideBinding(guideConfig,"sdoj").keys.empty(),"Guide default, shared and disabled");
  Require(cave::WithStickModifier("a:b1,leftstick:b3,b:b2,",1,"b1")=="b:b2,leftstick:b1," &&
          cave::WithStickModifier("a:b1,leftstick:b3,b:b2,",0,"b1")=="a:b1,leftstick:b3,b:b2,",
          "Shift only changes the runtime mapping");
  const auto map=ParsePadMap("a:b1,dpleft:h0.8,rightx:a0~,platform:Windows,crc:0000,");
  Require(map.size()==3 && ParsePadMap(SerializePadMap(map))==map,"Controller mapping lost button, hat or axis bindings");
}
#include "instance_checks.h"
#include "visual_checks.h"
void ColdReadback(const fs::path& root,std::wstring_view expected_language,std::wstring_view nickname,std::wstring_view game,int width,int height) {
  const auto before=Ini::ReadText(ConfigPath(root));
  Frame frame(root);
  Require(cave::launcher::LanguageCode(language)==Utf8(expected_language),"Cold language readback");
  Require(ControlText(frame.app.nickname_control)==nickname,"Cold nickname readback");
  Require(Catalogue()[frame.app.selected].id==Utf8(game),"Independent cold process did not restore the selected game");
  Require(!frame.app.SelectedDisplay().fullscreen && frame.app.SelectedDisplay().width==unsigned(width) &&
          frame.app.SelectedDisplay().height==unsigned(height),"Cold display selection readback");
  Require(ControlText(frame.app.save_control)==T(L"保存"),"Cold localized controls");
  Require(Ini::ReadText(ConfigPath(root))==before,"Readback changed configuration");
  Require(ResolveSettings(Ini::Load(ConfigPath(root)),"sdoj").sdoj_frame_delay==0,
          "Cold startup did not resolve SDOJ's default 0V");
  Require(ResolveSettings(Ini::Load(ConfigPath(root)),"espgaluda2").g2_frame_delay==0,
          "Cold startup did not resolve G2's default 0V");
  Require(!ResolveSettings(Ini::Parse("[collection]\nlanguage=en\n"),"espgaluda2").english_translation,
          "Existing profiles keep the original G2 menu regardless of launcher language");
  const auto translated=Ini::Parse("[game.espgaluda2]\nenglish_translation=true\nframe_delay=2\n");
  const auto g2=ResolveSettings(translated,"espgaluda2");
  Require(g2.english_translation && g2.g2_frame_delay==2 &&
          !ResolveSettings(translated,"futari").english_translation,"G2 language override is per title");
  for(const std::string id:{"futari","sdoj","ibara","espgaluda","daioujou-ps2"}) {
    const auto en=Ini::Parse("[game."+id+"]\nenglish_translation=true\n");
    Require(ResolveSettings(en,id).english_translation &&
            !ResolveSettings(en,"espgaluda2").english_translation &&
            !ResolveSettings(translated,id).english_translation,"Per-game menu language isolation");
  }
}
void Restart(const fs::path& root,std::wstring_view code,std::wstring_view nickname,std::wstring_view game) {
  std::wstring executable(32768,L'\0');
  const auto size=GetModuleFileNameW(nullptr,executable.data(),DWORD(executable.size()));
  Require(size && size<executable.size(),"Locate cold-start test program");executable.resize(size);
  auto command=QuoteArgument(executable)+L" --readback "+QuoteArgument(root.native())+L" "+QuoteArgument(code)+L" "+QuoteArgument(nickname)+L" "+QuoteArgument(game);
  auto saved=ResolveSharedSettings(Ini::Load(ConfigPath(root)));
  command+=L" "+std::to_wstring(saved.window_width)+L" "+std::to_wstring(saved.window_height);
  STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
  Require(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process),"Start independent readback process");
  CloseHandle(process.hThread);
  const auto waited=WaitForSingleObject(process.hProcess,10000);DWORD exit_code=1;
  GetExitCodeProcess(process.hProcess,&exit_code);CloseHandle(process.hProcess);
  Require(waited==WAIT_OBJECT_0 && exit_code==0,"Independent process did not read back saved settings");
}
void ArtworkStateChecks() {
  LibraryRenderer renderer{language};
  for(size_t index=0;index<LauncherCatalogue().size();++index) {
    const auto& cover=renderer.Image(index,false);
    const auto& missing=renderer.Image(index,true);
    Require(cover.cacheKey()==renderer.Image(index,false).cacheKey() &&
            missing.cacheKey()==renderer.Image(index,true).cacheKey(),"Decoded artwork must be reused");
    Require(cover.cacheKey()!=missing.cacheKey(),"Missing-data cover lost its colour variant");
  }
  const auto image=renderer.Image(0,true).scaled(64,64).convertToFormat(QImage::Format_RGB32);
  const std::span pixels(image.constBits(),size_t(image.sizeInBytes()));
  unsigned minimum=255,maximum=0;
  for(size_t index=0;index<pixels.size();index+=4) {
    Require(pixels[index]==pixels[index+1] && pixels[index+1]==pixels[index+2],"Missing-data artwork must be neutral grey");
    minimum=std::min(minimum,unsigned(pixels[index]));maximum=std::max(maximum,unsigned(pixels[index]));
  }
  Require(maximum-minimum>40,"Grey artwork must preserve image detail");
}
void GameExitChecks() {
  using cave::launcher::ExitButtons;
  Fixture fixture;
  const auto config=ConfigPath(fixture.root);
  Write(config,"[collection]\ncheck_for_updates=false\n");
  Frame frame(fixture.root,"futari");
  auto& app=frame.app;
  const auto defaults=ReadGameExitShortcuts(Ini::Load(config),fixture.root,"futari");
  for(const auto& game:Catalogue()) {
    const auto shortcuts=ReadGameExitShortcuts(Ini::Load(config),fixture.root,game.id);
    Require(shortcuts.keyboard==ExitKeys{} && shortcuts.buttons.empty() && shortcuts.controller_bindings.empty(),
            "Unconfigured game must have no exit shortcut");
  }
  Write(config,"[collection]\ngame_exit_key=F12\n");
  const auto single_key=ReadGameExitShortcuts(Ini::Load(config),fixture.root,"futari");
  for(const auto game:{"donpachi","dodonpachi"})
    Require(ReadGameExitShortcuts(Ini::Load(config),fixture.root,game).keyboard==ExitKeys{VK_F12},
            "A recorded exit key must also apply to the arcade games");
  Write(config,"[collection]\nbig_picture_exit_key= F12\nbig_picture_exit_buttons= START + Select\n");
  Require(ReadGameExitShortcuts(Ini::Load(config),fixture.root,"futari").keyboard==ExitKeys{VK_F12},"Legacy single exit key");
  Write(config,"[collection]\ngame_exit_key=Control + F12\nbig_picture_exit_key=Escape\nbig_picture_exit_buttons=START + Select\n");
  const auto custom=ReadGameExitShortcuts(Ini::Load(config),fixture.root,"futari");
  Require(custom.keyboard==ExitKeys{VK_CONTROL,VK_F12} && custom.buttons==ExitButtons{"start","back"},"Custom game exit bindings");
  Write(config,"[collection]\ngame_exit_key=none\nbig_picture_exit_key=F12\nbig_picture_exit_buttons=none\n");
  const auto disabled=ReadGameExitShortcuts(Ini::Load(config),fixture.root,"futari");
  Require(disabled.keyboard==ExitKeys{} && disabled.buttons.empty(),"Game exit shortcuts could not be disabled");
  Require(!cave::launcher::ParseExitButtons("Start + Start") && !cave::launcher::ParseExitButtons("Start +"),
          "Big Picture accepted an invalid controller combination");
  using cave::launcher::ExitPadBinding;
  using cave::launcher::PressedExitPadInputs;
  using cave::launcher::RecordExitBinding;
  using cave::launcher::ParseExitPadBinding;
  const cave::launcher::controls::PadSnapshot neutral{{0,0},{0},{0}};
  const auto press=[](std::string& first,const std::vector<std::string>& held) {return RecordExitBinding<std::string>(first,held);};
  std::string first;
  Require(!press(first,PressedExitPadInputs(neutral,{{1,0},{0},{0}})) &&
          press(first,PressedExitPadInputs(neutral,{{0,1},{0},{0}}))==ExitPadBinding{"b0"},"Separate presses recorded as a chord");
  first.clear();
  Require(!press(first,{"b0"}) && press(first,{"b0","b1"})==ExitPadBinding{"b0","b1"},"Two overlapping buttons did not bind");
  Require(PressedExitPadInputs(neutral,{{0,1},{-32768},{0}})==std::vector<std::string>{"b1","-a0"} &&
          PressedExitPadInputs(neutral,{{1,0},{0},{1}})==std::vector<std::string>{"b0","h0.1"},"Arcade stick or D-pad chord did not bind");
  Require(PressedExitPadInputs({{1,0},{0},{0}},{{1,1},{0},{0}})==std::vector<std::string>{"b1"},"An input held before rebinding entered the chord");
  Require(ParseExitPadBinding("b1")==ExitPadBinding{"b1"} && ParseExitPadBinding("b1,+a0")==ExitPadBinding{"b1","+a0"} &&
          !ParseExitPadBinding("b1,b1"),"Stored controller binding did not round-trip");
  std::uint16_t first_key{};
  const std::array control{std::uint16_t(VK_CONTROL)};
  Require(!RecordExitBinding<std::uint16_t>(first_key,control) &&
          RecordExitBinding<std::uint16_t>(first_key,{})==ExitKeys{VK_CONTROL},"Keyboard tap could not bind a single key");
  first_key=0;
  Require(!RecordExitBinding<std::uint16_t>(first_key,control) &&
          RecordExitBinding<std::uint16_t>(first_key,custom.keyboard)==custom.keyboard,"Keyboard overlap did not record a chord");

  const auto create_game=[] {
    const auto window=CreateWindowExW(0,L"STATIC",L"Game exit fixture",WS_OVERLAPPEDWINDOW,
                                      0,0,200,200,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Require(window!=nullptr,"Create hidden game window");
    return window;
  };
  auto game=create_game();
  const auto pid=GetCurrentProcessId();
  const auto check_close=[&](bool expected,const char* reason) {
    MSG message{};
    const bool found=PeekMessageW(&message,game,WM_CLOSE,WM_CLOSE,PM_REMOVE) && message.message==WM_CLOSE;
    Require(found==expected,reason);
    if(found)DispatchMessageW(&message);
  };
  update_foreground=game;
  app.game_exit_shortcuts=defaults;
  app.child.emplace(nullptr,pid);
  app.active_game="futari";
  app.GameExitKey(VK_ESCAPE,false);
  check_close(false,"Default Escape closed a desktop-launched game");
  app.GameExitKey(VK_ESCAPE,true);
  app.game_exit_shortcuts=single_key;
  app.GameExitKey(VK_F12,false);
  check_close(true,"A configured single key did not close a desktop-launched game");
  app.GameExitKey(VK_F12,true);
  app.ChildTick();
  Require(!app.child && !app.BigPicture(),"Desktop game exit changed the launcher mode");

  game=create_game();
  update_foreground=game;
  app.SetBigPicture(true);
  const auto selected=app.selected;
  app.game_exit_shortcuts=custom;
  app.child.emplace(nullptr,pid+1);
  app.GameExitKey(VK_LCONTROL,false);
  app.GameExitKey(VK_F12,false);
  check_close(false,"Exit shortcut affected a window from another process");

  app.child.emplace(nullptr,pid);
  app.active_game="futari";
  app.GameExitKey(VK_F12,false);
  check_close(false,"A held keyboard chord closed the game on focus");
  app.GameExitKey(VK_F12,true);
  app.GameExitKey(VK_LCONTROL,true);
  app.GameExitKey(VK_F12,false);
  app.GameExitKey(VK_ESCAPE,false);
  check_close(false,"An incomplete chord or former exit key closed the game");
  held_exit_key=VK_F12;
  app.GameExitKey(VK_LCONTROL,false);
  check_close(true,"The full keyboard chord did not request a normal game window close");
  Require(!IsWindow(game),"The game window did not handle WM_CLOSE");
  update_foreground=app.hwnd;
  const auto previous_focus_requests=foreground_requests;
  app.ChildTick();
  Require(!app.child && app.BigPicture() && app.selected==selected && foreground_requests==previous_focus_requests+1,
          "Game exit did not return focus to the same Big Picture card");
  Require(app.exit_keys_awaiting_release==ExitKeys{0,VK_F12},"The exit key was not held until release on return");
  held_exit_key=0;
  app.MenuControllerTick();
  app.BigPictureKeyboard(VK_ESCAPE,false);
  Require(app.menu_open,"A new Esc press was ignored after returning");
  update_foreground=nullptr;
}
int DirectGameHost() {
  const auto title=L"EVAC direct game fixture "+std::to_wstring(GetCurrentProcessId());
  const auto window=CreateWindowExW(0,L"STATIC",title.c_str(),WS_POPUP|WS_VISIBLE,
      -30000,-30000,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
  Require(window!=nullptr,"Create direct game window");
  const auto deadline=GetTickCount64()+6500;
  while(IsWindow(window) && GetTickCount64()<deadline) {
    MSG message{};
    while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
    Sleep(10);
  }
  return IsWindow(window)?1:37;
}
void DirectGameExitChecks() {
  Fixture fixture;
  RunningGame game(fixture.root);
  wchar_t executable[32768]{};
  Require(GetModuleFileNameW(nullptr,executable,std::size(executable))!=0,"Locate direct game fixture");
  LaunchSpec spec{};spec.paths.root=fixture.root;spec.executable=executable;spec.arguments={L"--direct-game"};
  game.child.emplace(StartGame(spec));game.active_game="futari";
  const auto title=L"EVAC direct game fixture "+std::to_wstring(game.child->pid());
  for(unsigned i=0;i<400 && !update_foreground;++i){update_foreground=FindWindowW(L"STATIC",title.c_str());if(!update_foreground)Sleep(10);}
  Require(update_foreground!=nullptr,"Find direct game window");
  direct_game_key.header.dwType=RIM_TYPEKEYBOARD;
  direct_game_key.data.keyboard.VKey=VK_ESCAPE;
  std::thread key([]{
    for(unsigned i=0;i<400;++i) {
      const auto input=FindWindowExW(HWND_MESSAGE,nullptr,L"EVACPCLabel.DirectGameInput",nullptr);
      if(input) {
        PostMessageW(input,WM_INPUT,RIM_INPUTSINK,reinterpret_cast<LPARAM>(&direct_game_key));
        return;
      }
      Sleep(10);
    }
  });
  GameExitShortcuts shortcuts{};shortcuts.keyboard[0]=VK_ESCAPE;
  game.WaitDirect(std::move(shortcuts));key.join();update_foreground=nullptr;
  Require(game.close_shortcut==cave::launcher::reports::CloseShortcut::Keyboard && game.child->ExitCode()==37,
          "Direct launch must handle a configured Esc and preserve the game's exit code");
}
// Model a third-party game that destroys its last window but stalls during shutdown.
void LingeringGameHost() {
  const auto title=L"EVAC lingering game fixture "+std::to_wstring(GetCurrentProcessId());
  const auto window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",title.c_str(),WS_POPUP|WS_VISIBLE,
                                    -30000,-30000,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
  Require(window!=nullptr,"Create lingering game window");
  const auto deadline=GetTickCount64()+15000;
  while(GetTickCount64()<deadline) {
    MSG message{};
    while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
    Sleep(10);
  }
}
void ExternalExitCleanupChecks() {
  Fixture fixture;
  Frame frame(fixture.root,"sdoj");
  auto& app=frame.app;
  wchar_t executable[32768]{};
  Require(GetModuleFileNameW(nullptr,executable,std::size(executable))!=0,"Locate lingering game fixture");
  LaunchSpec spec{};
  spec.paths.root=fixture.root;spec.executable=executable;spec.arguments={L"--lingering-game"};
  app.child.emplace(StartGame(spec));app.active_game="sdoj";
  app.external_session.emplace(fixture.root);
  const auto title=L"EVAC lingering game fixture "+std::to_wstring(app.child->pid());
  HWND window{};
  // FindWindow can see the title before CreateWindowEx finishes showing it.
  for(unsigned i=0;i<400;++i) {
    window=FindWindowW(L"STATIC",title.c_str());
    if(window && IsWindowVisible(window))break;
    Sleep(10);
  }
  Require(window && IsWindowVisible(window),"Timed out waiting for the tool window to become visible");
  Require(window && !AllProcessWindowsClosed(app.child->pid()),"Even an owned or tool window must protect a running game");
  app.RequestGameExit(window,cave::launcher::reports::CloseShortcut::Keyboard);
  for(unsigned i=0;i<400 && IsWindow(window);++i)Sleep(10);
  Require(!IsWindow(window) && !app.child->ExitCode(),"Fixture did not survive closing its last window");
  app.FinishEandisExit(1000);
  app.FinishEandisExit(10999);
  Require(!app.child->ExitCode() && !app.eandis_exit_finished,"Graceful shutdown was interrupted");
  app.FinishEandisExit(11000);
  Require(app.eandis_exit_finished,"Stalled windowless eandis process was not cleaned up");
  app.child->Wait();
  Require(app.child->ExitCode()==ERROR_CANCELLED,"Unexpected external cleanup exit code");
  app.ChildTick();
  Require(!app.child && !app.external_session && app.message.empty(),"Could not return to library after requested cleanup");
}
void BigPictureBindingChecks() {
  Fixture fixture;
  const auto config=ConfigPath(fixture.root);
  const std::string remap="[keyboard]\nstart=1\n[game.futari.keyboard]\nstart=2\n";
  const auto check=[&](Frame& frame,WPARAM confirm,WPARAM ignored) {
    auto& app=frame.app;
    app.SetBigPicture(true);
    app.rows[app.selected].inspection.state="needs_verification";
    App::Window(app.hwnd,WM_KEYDOWN,ignored,0);
    Require(!app.work,"Big Picture used the previous or per-game Start binding");
    App::Window(app.hwnd,WM_KEYDOWN,confirm,1L<<30);
    Require(!app.work,"Holding Start requested another launch");
    App::Window(app.hwnd,WM_KEYDOWN,confirm,0);
    Require(app.work && app.work->starting,"Configured Start did not launch the selected game");
    frame.Settle();
  };
  {
    Frame frame(fixture.root,"futari");
    Write(config,remap);
    frame.app.ReloadPreferences();
    check(frame,'1',VK_RETURN);
  }
  {
    Frame frame(fixture.root,"futari");
    check(frame,'1','2');
    Write(config,"[collection]\ncheck_for_updates=false\n");
    frame.app.ReloadPreferences();
    check(frame,VK_RETURN,'1');
  }
}
void ScanChecks() {
  Fixture fixture;
  Frame frame(fixture.root,"futari");
  auto& app=frame.app;
  app.Select(3);
  for(auto& row:app.rows)row.inspection.state="checking";
  app.Refresh();
  Require(!app.busy && !app.work && app.scanQueue.Active(),"Scan blocked launcher controls");
  const auto deliver=[&] {
    Require(WaitForSingleObject(app.scanWorker.native_handle(),10000)==WAIT_OBJECT_0,"Slow inspection");
    MSG event{};
    Require(PeekMessageW(&event,app.hwnd,kInspectionDone,kInspectionDone,PM_REMOVE)!=0,"Missing row notification");
    DispatchMessageW(&event);
  };
  app.Select(2);
  app.Select(5,false);
  deliver();
  Require(app.rows[3].inspection.state!="checking" && app.rows[0].inspection.state=="checking",
          "Initial selection was not published independently");
  deliver();
  Require(app.rows[5].inspection.state!="checking" && app.rows[2].inspection.state=="checking",
          "Most recent selection did not run next");
  app.SetBigPicture(true);
  app.rows[5].inspection.state="needs_verification";
  app.LaunchSelected();
  Require(app.work && app.work->starting && app.scanWorker.joinable(),
          "Launch waited for another card's pending result");
  frame.Settle();
}
void GuideCopyCheck() {
  Fixture fixture;
  Frame frame(fixture.root,"guwange");
  auto& app=frame.app;
  ShowWindow(app.hwnd,SW_SHOW);
  QString selected;
  QTimer::singleShot(150,[&] {
    auto* page=app.renderer.pageView;
    if(!page)return;
    auto* manual=page->findChild<QLabel*>("manual");
    auto* area=page->findChild<QScrollArea*>();
    area->verticalScrollBar()->setValue(manual->mapTo(area->widget(),QPoint()).y()-10);
    QApplication::processEvents();
    auto child=reinterpret_cast<HWND>(page->winId());
    auto mouse=[&](UINT message,int x) {
      auto pt=manual->mapTo(page,QPoint(x,50))*page->devicePixelRatioF();
      SendMessageW(child,message,message==WM_LBUTTONUP?0:MK_LBUTTON,MAKELPARAM(pt.x(),pt.y()));
      QApplication::processEvents();
    };
    mouse(WM_LBUTTONDOWN,3);
    mouse(WM_MOUSEMOVE,18);
    mouse(WM_MOUSEMOVE,38);
    mouse(WM_MOUSEMOVE,120);
    mouse(WM_LBUTTONUP,120);
    selected=manual->selectedText();
    if(!selected.isEmpty()) {
      BYTE keys[256]{};
      keys[VK_CONTROL]=keys[VK_LCONTROL]=0x80;
      SetKeyboardState(keys);
      for(auto target:{child,app.hwnd}) {
        QApplication::clipboard()->setText("before");
        SendMessageW(target,WM_KEYDOWN,'C',0x002e0001);
        SendMessageW(target,WM_KEYUP,'C',0xc02e0001);
        QApplication::processEvents();
        if(QApplication::clipboard()->text()!=selected) {
          fprintf(stderr,"Ctrl+C missed by %s\n",target==child?"Qt child":"native host");
          selected.clear();
          break;
        }
      }
      keys[VK_CONTROL]=keys[VK_LCONTROL]=0;
      SetKeyboardState(keys);
    }
    page->reject();
  });
  app.OpenGamePage(app.selected);
  Require(!selected.isEmpty(),"Mouse selection and Ctrl+C in both windows");
  bool copied=false;
  if(OpenClipboard(nullptr)) {
    if(auto data=GetClipboardData(CF_UNICODETEXT)) {
      if(auto text=static_cast<const wchar_t*>(GlobalLock(data))) {
        copied=QString::fromWCharArray(text)==selected;
        GlobalUnlock(data);
      }
    }
    CloseClipboard();
  }
  Require(copied,"Windows clipboard should retain guide text after returning to the library");
}
void BackupChecks() {
  Fixture fixture;
  auto root=fixture.root;
  auto cfg=root/"user-data/config.ini";
  auto save=root/"user-data/sdoj/player/slot.dat";
  const std::string old="; custom\n[collection]\nlanguage = ja\nother = xyz\ngame_data_root = old/game-data\n"
      "[display]\nportrait = panels\nwindow_width = 1440\nwindow_height = 900\n[keyboard]\nsouth = Numpad0\n"
      "[game.futari]\ndata_dir = private-disc\ndlc_dir = extra\n[provider.eandis.sdoj]\ndata_dir = other-disc\n";
  Write(root/"config.ini",old);
  Write(save,"original");
  backup::UpgradeConfig(root);
  const auto after=Ini::ReadText(cfg);
  Require(after.find("; custom")!=std::string::npos && after.find("other = xyz")!=std::string::npos &&
          after.find("1440")!=std::string::npos && Ini::Parse(after).Get("game.sdoj","shared_save_copy"),"Add missing config keys");
  const auto upgraded=Ini::Parse(after);
  Require(!upgraded.Get("display","portrait"),"Obsolete test key breaks strict guest runtimes");
  Require(upgraded.DataDirectory(FindGame("futari"))=="private-disc" &&
          upgraded.ContentDirectory(FindGame("futari"))=="extra" &&
          upgraded.DataDirectory(FindGame("sdoj"))=="old/game-data/sdoj" &&
          upgraded.Get("provider.eandis.sdoj","data_dir")->text=="other-disc" &&
          ResolveSettings(upgraded,"futari").keyboard[4].keys[0]==96 &&
          upgraded.Get("xbox360_intro","enabled") && Ini::ReadText(save)=="original","Legacy settings changed");
  backup::UpgradeConfig(root);
  auto backups=fs::directory_iterator(root/"backups/config");
  Require(backups!=fs::directory_iterator{} && Ini::ReadText(backups->path()/"config.ini")==old &&
          ++backups==fs::directory_iterator{} && Ini::ReadText(cfg)==after,"Expected one exact config backup");
  auto first=backup::Create(root);
  Write(save,"changed");
  Write(cfg,"[collection]\nlanguage = en\n");
  auto second=backup::Restore(root,first);
  Require(Ini::ReadText(cfg)==after && Ini::ReadText(save)=="original" &&
          Ini::ReadText(second/"sdoj/player/slot.dat")=="changed","Restore settings and saves together");
  Write(first/"sdoj/player/slot.dat","bad");
  bool rejected=false;
  try{backup::Restore(root,first);}catch(...){rejected=true;}
  Require(rejected && Ini::ReadText(save)=="original","Corrupt backup changed live data");
}
void GamePageChecks() {
  BackupChecks();
  for(const auto& guide:cave::launcher::kModeGuides) {
    const std::string_view edition=guide.edition,mode=guide.mode;
    for(auto lang:{Language::Chinese,Language::Japanese,Language::English}) {
      QString content=QString::fromUtf8(guide.lives.Get(lang));
      for(const auto& section:cave::launcher::kGuideSections)if(section.Matches(guide)) {
        content+=QString::fromUtf8(section.title.Get(lang));
        content+=QString::fromUtf8(section.text.Get(lang));
      }
      if(guide.id=="futari" && (edition=="Ver.1.5" || edition=="Black Label")) {
        Require(!content.contains("1.01"),"Base and Black Label guides must not reference 1.01");
        if(edition=="Black Label")Require(!content.contains("1.5"),"Black Label must stand alone");
      }
      if(guide.id=="ibara" && edition!="Arcade") {
        Require(edition=="Arrange" && mode.empty() && content.contains("×300") &&
                content.contains("^10,000^36") && content.contains("^60^18,000^16"),
                "Ibara Arrange tab and rank tables");
      }
      if(guide.id=="daioujou" || guide.id=="daioujou-ps2") {
        if(edition=="White Label" || mode=="White Label")
          Require(!content.contains("Black Label") && !content.contains("黑版") && !content.contains("黒版"),"White Label guide separation");
        if(edition=="Black Label")
          Require(!content.contains("White Label") && !content.contains("白版"),"Black Label guide separation");
      }
    }
    auto hasSectionText=[&](const char* phrase){
      for(const auto& section:cave::launcher::kGuideSections)
        if(section.Matches(guide) && QString::fromUtf8(section.text.Get(Language::Chinese)).contains(QString::fromUtf8(phrase)))return true;
      return false;
    };
    if(guide.id.starts_with("esp")) {
      Require(mode!="Irori’s Room" && !hasSectionText("护罩"),"Retired ESP guide mode or terminology");
      if(guide.id=="esprade-arcade" || (guide.id=="esprade" && mode=="Arcade"))
        Require(hasSectionText("^Yusuke^学校^") && hasSectionText("^J-B 5th^商场^") && hasSectionText("^Irori^湾岸^"),"ESP Ra.De. A routes");
      if(guide.id=="espgaluda" && mode=="Arrange")
        Require(hasSectionText("三分之一的能量"),"Arrange barrier cost");
    }
    if(guide.id=="ketsui") {
      Require(!hasSectionText("DOOM"),"Chinese Ketsui name");
      Require(hasSectionText("光翼")== (mode=="Ura · Loop 2"),"DOOM only belongs in Ura");
      Require(hasSectionText("反击雷的爆风")== (mode=="Ura · Loop 2"),"DOOM counterbomb route");
    }
    if(guide.id=="espgaluda")
      Require(hasSectionText("中央大水晶")== (mode=="Arcade"),"Jakou crystal shield");
    if(guide.id=="daioujou" && (edition=="White Label" || edition=="Black Label"))
      Require(hasSectionText("^Boss 战^120 帧^80 帧"),"DOJ player side Hyper timing");
    if(guide.id=="sdoj")
      Require(hasSectionText("^Boss 战^120 帧")== (edition=="Arcade HD"),"SDOJ Hyper timing");
    if(guide.id=="espgaluda2")
      Require(hasSectionText("约 3 秒的护盾")== (edition=="Arcade"),"Kujaku shield edition");
    if(guide.id=="esprade" || guide.id=="esprade-arcade")
      Require(hasSectionText("飞出画面")== (mode=="Arcade" || guide.id=="esprade-arcade"),"Garra final form rules");
    if(guide.id=="dodonpachi")
      Require(hasSectionText("火蜂")== (mode=="Loop 2"),"Hibachi bomb shield loop");
    if(guide.id=="donpachi")
      Require(hasSectionText("射击等级归零") && hasSectionText("小 P"),"DonPachi partial power retention");
    if(guide.id=="dodonpachi") {
      Require(hasSectionText("^Shot^降一级^回到 Lv.1")== (mode=="Loop 1"),"DoDonPachi first loop weapon loss");
      Require(hasSectionText("射击和激光都只降一级")== (mode=="Loop 2"),"DoDonPachi second loop weapon loss");
    }
    if(std::string_view(guide.id)=="futari") {
      if(edition!="Arrange")
        Require(QString::fromUtf8(guide.lives.Get(Language::Chinese)).contains("没有雷的效果"),
                "Futari house checks the bomb state at destruction");
      if(mode!="Ultra")Require(!hasSectionText("9,999,999,999") && !hasSectionText("3,999,999,999"),"Unexpected total score cap");
      if(edition=="Ver.1.5")Require(hasSectionText("两个计数各扣 980")== (mode!="Maniac"),"Dual counter penalties");
      if(mode=="Maniac" && edition=="Ver.1.5")
        Require(hasSectionText("倍率扣 980") && hasSectionText("当前倍率的三分之一"),"Maniac multiplier penalties");
      if(edition=="Black Label" && (mode=="Maniac" || mode=="God"))
        Require(hasSectionText("Reco 扣 6,820") && hasSectionText("当前倍率的三分之一") && !hasSectionText("两个计数各扣"),"Black Label multiplier penalties");
      Require(hasSectionText("Ultra Score Cap")== (edition=="Ver.1.5" && mode=="Ultra"),"Ultra option edition");
      Require(hasSectionText("Spiritual Larsa")== (edition=="Black Label" && mode=="God"),"Spiritual Larsa mode");
    }
    if(std::string_view(guide.id)=="sdoj")
      Require(hasSectionText("GPBONUS +999999999")== (edition=="Arcade HD"),"Overflow ruleset");
    if(std::string_view(guide.id)=="ketsui" && mode=="Loop 1")
      Require(hasSectionText("空Lock") && hasSectionText("反弹"),"Ketsui advanced techniques");
    Require(edition!="Practice" && edition!="Novice" && mode!="Arcade Challenge"
            && mode!="Arcade Osarai" && mode!="Bonds of Growth" && mode!="Super Easy" && mode!="Custom",
            "Training, Novice, Super Easy and Custom must stay out of the guide");
  }
  for(const auto& section:cave::launcher::kGuideSections) {
    bool reachable=false;
    for(const auto& guide:cave::launcher::kModeGuides)
      if(section.Matches(guide))reachable=true;
    Require(reachable,"Guide section must match a game and edition");
    for(auto lang:{Language::Chinese,Language::Japanese,Language::English}) {
      const auto text=QString::fromUtf8(section.text.Get(lang));
      const auto title=QString::fromUtf8(section.title.Get(lang));
      Require(!text.isEmpty() && !title.trimmed().isEmpty(),"Guide translation is empty");
      Require(!title.contains(" · ") && !title.contains("？") && !title.contains('?'),
              "Use a descriptive guide heading without a subtitle or question");
      int columns=0;
      for(const auto& line:text.split('\n')) {
        if(!line.startsWith('^')){columns=0;continue;}
        if(!columns)columns=line.count('^');
        Require(columns>=2 && columns==line.count('^'),"Inconsistent guide table columns");
      }
    }
  }
  Fixture fixture;
  if(auto data=qEnvironmentVariable("EVAC_TEST_DAIOUJOU_DATA");!data.isEmpty()) {
    const auto& target=FindGame("daioujou");
    const auto path=fs::canonical(data.toStdWString());
    SetDataDirectory(fixture.root,target,path);
    const auto selected=Ini::Load(ConfigPath(fixture.root)).DataDirectory(target);
    const auto inspection=InspectData(target,fixture.root,selected,CheckLevel::Full);
    fprintf(stderr,"DaiOuJou external data: %s (%u files, %u hashes)\n",inspection.state.c_str(),
            inspection.files_checked,inspection.hashes_checked);
    Require(inspection.data_dir==path && inspection.data_state==DataState::Verified,"External DaiOuJou verification");
  }
  Frame frame(fixture.root,"futari");
  auto& app=frame.app;
  const auto index=app.selected;
  const auto& game=LauncherCatalogue()[index];
  {
    const auto scale=float(GetDpiForWindow(app.hwnd))/96;
    SetWindowPos(app.hwnd,nullptr,0,0,int(840*scale),int(600*scale),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    app.Scroll(-app.layout.scroll);
    Require(app.layout.max_scroll()>0 && !(GetWindowLongPtrW(app.hwnd,GWL_STYLE)&WS_VSCROLL),
            "Scrolling library must use the painted handle");
    auto mouse=[&](UINT message,float y) {
      SendMessageW(app.hwnd,message,0,MAKELPARAM(int((app.layout.width-8)*scale),int(y*scale)));
    };
    mouse(WM_LBUTTONDOWN,app.ThumbTop()+8);
    Require(app.thumb_grab.has_value() && GetCapture()==app.hwnd,"Handle did not capture drag");
    mouse(WM_MOUSEMOVE,app.layout.footer());
    mouse(WM_LBUTTONUP,app.layout.footer());
    Require(!app.thumb_grab && app.layout.scroll==app.layout.max_scroll() && app.selected==index,
            "Dragging to the end must preserve game selection");
    mouse(WM_LBUTTONDOWN,app.layout.header()+2);
    mouse(WM_LBUTTONUP,app.layout.header()+2);
    Require(app.layout.scroll<app.layout.max_scroll(),"Track click did not page up");
    app.Scroll(-app.layout.scroll);
  }
  Require(BigPictureKey({},VK_F1)==MenuKey::Details,"F1 opens details");
  app.SetBigPicture(true);
  bool embedded=false;
  QTimer::singleShot(120,[&] {
    auto* view=app.renderer.pageView;
    if(!view)return;
    auto child=reinterpret_cast<HWND>(view->winId());
    RECT a{},b{};GetClientRect(app.hwnd,&a);GetClientRect(child,&b);
    auto* area=view->findChild<QScrollArea*>("guideScroll");
    auto* tabs=view->findChild<QTabBar*>("guideEditions");
    app.renderer.PageInput(MenuKey::Right);
    QApplication::processEvents();
    // At 4K/100% the entire guide can fit. Exercise scrolling with a
    // shorter viewport in that case, keeping the native host at full size.
    if(area && area->verticalScrollBar()->maximum()==0) {
      fprintf(stderr,"Guide fits full viewport (%d px), checking constrained scroll\n",area->height());
      area->setMaximumHeight(500);
      QApplication::processEvents();
    }
    app.renderer.PageInput(MenuKey::Down);
    embedded=GetParent(child)==app.hwnd && (GetWindowLongPtrW(child,GWL_STYLE)&WS_CHILD)
          && a.right==b.right && a.bottom==b.bottom && area && area->verticalScrollBar()->value()>0
          && !QApplication::activeModalWidget();
    auto* back=view->findChild<QAbstractButton*>("back");
    embedded=embedded && back && back->isVisible() && back->mapTo(view,QPoint(0,back->height())).y()<=area->mapTo(view,QPoint()).y();
    embedded=embedded && tabs && tabs->currentIndex()==1;
    if(area)area->setMaximumHeight(QWIDGETSIZE_MAX);
    QApplication::processEvents();
    if(!embedded)fprintf(stderr,"detail bounds %ld x %ld host %ld x %ld tab=%d scroll range=%d\n",
          b.right,b.bottom,a.right,a.bottom,tabs?tabs->currentIndex():-1,area?area->verticalScrollBar()->maximum():-1);
    if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty())
      view->grab().save(folder+"/big-details.png");
    app.renderer.PageInput(MenuKey::Back);
  });
  app.BigPictureKeyboard(VK_F1,false);
  Require(embedded && app.BigPicture() && app.selected==index && !app.renderer.pageView && !app.menu_open,
          "Big Picture must embed, navigate and return from details on the selected card");
  app.SetBigPicture(false);
  auto checkLinuxVersion=[](QWidget* dialog,const QString& repository) {
    const auto tags=dialog->findChildren<QLabel*>("platform");
    bool linked=false;
    for(auto* link:dialog->findChildren<QAbstractButton*>("link"))
      if(link->isEnabled() && link->toolTip()=="https://github.com/"+repository)linked=true;
    int actions=0;
    for(auto* b:dialog->findChildren<QAbstractButton*>())
      if(b->property("versionAction").isValid())++actions;
    return tags.size()==6 && !tags[3]->isEnabled() && tags[4]->isEnabled() && !tags[5]->isEnabled()
      && linked
      && dialog->findChild<QLabel*>("unsupported") && actions==1;
  };
  std::map<Language,int> platformColumn;
  Require(game.id=="futari" && game.DisplayName()=="虫姫さまふたり","Futari title should not contain an edition");
  for(auto lang:{Language::Chinese,Language::Japanese,Language::English}) {
    LibraryRenderer renderer(lang);
    bool verified=false;
    QTimer::singleShot(60,[&] {
      auto* dialog=renderer.pageView;
      if(!dialog)return;
      auto* editions=dialog->findChild<QTabBar*>("guideEditions");
      auto* modes=dialog->findChild<QTabBar*>("guideModes");
      const auto platforms=dialog->findChildren<QLabel*>("platform");
      if(editions && modes && checkLinuxVersion(dialog,"cerroverb/futari-linux") && platforms[2]->text()=="macOS" && !platforms[2]->isEnabled() && platforms[0]->text()=="Windows" && platforms[1]->text()=="Linux" && editions->count()==4 && modes->count()==3 &&
         editions->tabText(0)=="Ver.1.5" && modes->tabText(2)=="Ultra") {
        auto* area=dialog->findChild<QScrollArea*>("guideScroll");
        auto* manual=dialog->findChild<QLabel*>("manual");
        auto wheel=[&](QWidget* target) {
          const auto pos=target->rect().center();
          QWheelEvent event(pos,target->mapToGlobal(pos),{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
          QApplication::sendEvent(target,&event);
        };
        auto selectedFont=QRawFont::fromFont(manual->font());
        bool scrolled=area && manual && manual->isVisible() && !manual->text().isEmpty();
        if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty())
          fprintf(stderr,"guide font %.3f %s / %s\n",dialog->devicePixelRatioF(),qPrintable(manual->font().family()),qPrintable(selectedFont.familyName()));
        QTextLayout mixed(QStringLiteral("EVAC 琳 ゲーム"),manual->font());
        mixed.beginLayout();mixed.createLine();mixed.endLayout();
        bool english=false,cjk=false;
        for(const auto& run:mixed.glyphRuns()) {
          english|=run.rawFont().familyName().contains("Saira");
          cjk|=run.rawFont().familyName().contains("WenYuan");
        }
        scrolled=scrolled && selectedFont.isValid() && english && cjk;
        scrolled=scrolled && manual->text().startsWith("<p") &&
                 manual->text().contains(QStringLiteral("<b>%1</b>").arg(QString::fromWCharArray(Translate(lang,L"奖命")))) &&
                 !manual->text().contains("得分系统");
        auto* outer=dialog->findChild<QScrollArea*>("detailsScroll");
        const QPoint tabsAt=editions->mapTo(dialog,QPoint());
        for(QWidget* target:{static_cast<QWidget*>(editions),static_cast<QWidget*>(modes),static_cast<QWidget*>(manual)}) {
          const int previous=area->verticalScrollBar()->value();
          wheel(target);
          if(area->verticalScrollBar()->value()<=previous)fprintf(stderr,"wheel %s failed at %d of %d\n",qPrintable(target->objectName()),previous,area->verticalScrollBar()->maximum());
          scrolled=scrolled && area->verticalScrollBar()->value()>previous &&
                    editions->currentIndex()==0 && modes->currentIndex()==0 &&
                    outer && outer->verticalScrollBar()->value()==0 && editions->mapTo(dialog,QPoint())==tabsAt;
        }
        area->verticalScrollBar()->setValue(0);
        scrolled=scrolled && area->horizontalScrollBar()->maximum()==0 && !manual->text().contains("黑版");
        auto* back=dialog->findChild<QAbstractButton*>("back");
        scrolled=scrolled && back && back->isVisible() && back->mapTo(dialog,QPoint(0,back->height())).y()<=area->mapTo(dialog,QPoint()).y();
        const auto first=manual->text();
        modes->setCurrentIndex(1);
        const bool changed=first!=manual->text();
        editions->setCurrentIndex(1);
        modes->setCurrentIndex(2);
        verified=changed && modes->tabText(2)=="God" && manual->text().contains("30000");
        if(lang==Language::English)verified=changed && modes->tabText(2)=="God" && manual->text().contains("30,000");
        modes->setCurrentIndex(0);
        verified=verified && scrolled && manual->text().contains("<table") && manual->text().contains("79,992") && manual->text().contains("9,999") && manual->text().contains("6,820");
        if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty()) {
          QApplication::processEvents();
          dialog->grab().save(folder+"/"+QString::fromLatin1(LanguageCode(lang))+".png");
          area->verticalScrollBar()->setValue(390);
          dialog->grab().save(folder+"/guide-"+QString::fromLatin1(LanguageCode(lang))+".png");
        }
        editions->setCurrentIndex(2);
        verified=verified && editions->tabText(2)=="Ver.1.01" && modes->currentIndex()==0 && modes->tabText(2)=="Ultra";
      }
      if(auto* back=dialog->findChild<QAbstractButton*>("back"))back->click();
      else dialog->reject();
    });
    const auto action=renderer.GamePage(nullptr,reinterpret_cast<quintptr>(app.hwnd),index,app.rows[index],false);
    Require(!action && verified,"Edition tabs must rebuild modes, translate and scroll without changing tabs");
  }
  for(auto lang:{Language::Chinese,Language::Japanese,Language::English}) {
    LibraryRenderer renderer(lang);
    for(size_t i=0;i<LauncherCatalogue().size();++i)if(LauncherCatalogue()[i].id=="espgaluda2") {
      bool checked=false;
      QTimer::singleShot(80,[&] {
        auto* dialog=renderer.pageView;
        if(!dialog)return;
        auto* editions=dialog->findChild<QTabBar*>("guideEditions");
        auto* manual=dialog->findChild<QLabel*>("manual");
        auto* area=dialog->findChild<QScrollArea*>("guideScroll");
        checked=checkLinuxVersion(dialog,"cerroverb/espgaluda2-recomp") && manual && area && editions && editions->count()==3 &&
           manual->text().contains("48 px") && manual->text().contains("Lv.3") &&
           !manual->text().contains("Zahhak") && area->horizontalScrollBar()->maximum()==0;
        if(lang==Language::Chinese && checked) {
          const auto text=manual->text();
          checked=manual->textInteractionFlags().testFlag(Qt::TextSelectableByKeyboard) &&
                  text.contains("集中火力极高") && text.contains("＝61 石") && text.contains("多耗 50%") &&
                  text.contains("E 道具回复 50% 能量") && text.contains("满能量") && !text.contains("护罩") &&
                  text.indexOf("奖命")<text.indexOf("圣灵石的获取与持有上限") &&
                  text.contains("朝下方尖顶左侧持续射击，直到 1UP 出现") && !text.contains("「L」") &&
                  text.indexOf("单面结算")<text.indexOf("通关奖励");
        }
        if(checked) {
          auto* fold=dialog->findChild<QPushButton*>("foldVersions");
          if(fold && fold->isVisible() && !fold->isChecked())fold->click();
          QApplication::processEvents();
          auto* project=dialog->findChild<QAbstractButton*>("link");
          auto* badge=dialog->findChildren<QLabel*>("platform")[3];
          platformColumn[lang]=badge->mapTo(dialog,QPoint()).x();
          checked=project && project->isVisible() && std::abs(project->mapTo(dialog,project->rect().center()).y()-
              badge->mapTo(dialog,badge->rect().center()).y())<=1;
          if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty())
            dialog->grab().save(folder+"/esp-versions-"+QString::fromLatin1(LanguageCode(lang))+".png");
          area->verticalScrollBar()->setValue(manual->mapTo(area->widget(),QPoint()).y()-12);
          if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty())
            dialog->grab().save(folder+"/esp-"+QString::fromLatin1(LanguageCode(lang))+".png");
          editions->setCurrentIndex(1);
          checked=checked && area->verticalScrollBar()->isVisible() && manual->text().contains("1,000") && !manual->text().contains("48 px");
        }
        dialog->reject();
      });
      renderer.GamePage(nullptr,reinterpret_cast<quintptr>(app.hwnd),i,app.rows[i],false);
      Require(checked,"Espgaluda II normal drop table must not leak into Black Label");
    }
  }
  LibraryRenderer renderer(Language::Chinese);
  for(size_t i=0;i<LauncherCatalogue().size();++i) {
    const auto id=LauncherCatalogue()[i].id;
    if(id!="ketsui" && id!="daioujou")continue;
    bool checked=false;
    QTimer::singleShot(60,[&] {
      auto* dialog=renderer.pageView;
      if(!dialog)return;
      auto* editions=dialog->findChild<QTabBar*>("guideEditions");
      auto* modes=dialog->findChild<QTabBar*>("guideModes");
      auto* manual=dialog->findChild<QLabel*>("manual");
      if(editions && modes && manual) {
        if(id=="ketsui") {
          checked=modes->count()==3 && modes->tabText(0)=="一周目" &&
                  modes->tabText(1)=="表二周" && modes->tabText(2)=="里二周";
        } else {
          editions->setCurrentIndex(1);
          checked=modes->count()==2 && modes->tabText(0)=="一周目模式" &&
                  modes->tabText(1)=="二周目模式" && manual->text().contains("直接挑战绯蜂") &&
                  !manual->text().contains("至少三面拿到双倍蜂");
          modes->setCurrentIndex(1);
          checked=checked && manual->text().contains("至少三面拿到双倍蜂") &&
                  !manual->text().contains("直接挑战绯蜂");
        }
      }
      dialog->reject();
    });
    renderer.GamePage(nullptr,reinterpret_cast<quintptr>(app.hwnd),i,app.rows[i],false);
    Require(checked,"Chinese loop labels and selected rules");
  }
  for(size_t i=0;i<LauncherCatalogue().size();++i)if(LauncherCatalogue()[i].id=="sdoj") {
    bool single=false;
    QTimer::singleShot(60,[&] {
      auto* dialog=renderer.pageView;
      if(!dialog)return;
      auto* editions=dialog->findChild<QTabBar*>("guideEditions");
      auto* modes=dialog->findChild<QTabBar*>("guideModes");
      auto* manual=dialog->findChild<QLabel*>("manual");
      auto* fold=dialog->findChild<QPushButton*>("foldVersions");
      if(fold && fold->isVisible()) {
        fold->click();
        QApplication::processEvents();
      }
      auto tags=dialog->findChildren<QLabel*>("platform");
      single=tags.size()==6 && tags.front()->isVisible();
      for(int k=0;single && k<3;++k)
        single=tags[k]->mapTo(dialog,QPoint()).x()==tags[k+3]->mapTo(dialog,QPoint()).x()
            && tags[k]->isEnabled()==(k!=2) && tags[k+3]->isEnabled()==(k!=2);
      single=single && editions && modes && manual && editions->count()==3 && manual->text().contains("朱理");
      if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty()) {
        dialog->grab().save(folder+"/os-zh.png");
        if(fold && fold->isChecked()) {
          fold->click();
          QApplication::processEvents();
        }
        auto* area=dialog->findChild<QScrollArea*>("guideScroll");
        area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
        dialog->grab().save(folder+"/sources-zh.png");
      }
      for(int n=0;single && n<editions->count();++n) {
        editions->setCurrentIndex(n);
        single=modes->isHidden();
      }
      dialog->reject();
    });
    renderer.GamePage(nullptr,reinterpret_cast<quintptr>(app.hwnd),i,app.rows[i],false,false,fixture.root);
    Require(single,"SDOJ ship variants belong in the text, not a second row");
    for(auto lang:{Language::Chinese,Language::Japanese,Language::English}) {
      LibraryRenderer view(lang);
      const auto& provider=BundledProvider("sdoj",Adapter::Sdoj);
      bool called=false,valid=false;
      view.installVersion=[&](size_t n,const Provider& p){called=n==i && p.id==provider.id;};
      QTimer::singleShot(80,[&] {
        auto* dialog=view.pageView;
        if(!dialog)return;
        auto* fold=dialog->findChild<QPushButton*>("foldVersions");
        if(fold && fold->isVisible() && !fold->isChecked())fold->click();
        QApplication::processEvents();
        auto* install=dialog->findChild<QPushButton*>("install");
        auto selections=dialog->findChildren<QPushButton*>("select");
        auto* dates=dialog->findChild<QLabel*>("versionDates");
        auto* error=dialog->findChild<QLabel*>("versionError");
        auto t=[&](const wchar_t* key){return QString::fromWCharArray(Translate(lang,key));};
        if(install && dates && error && selections.size()==2) {
          const int width=install->width();
          valid=install->isVisible() && install->isEnabled() && install->text()==t(L"安装");
          for(auto* b:selections)valid=valid && b->isVisible() && b->width()==selections.front()->width() &&
              b->text()==t(b->isEnabled()?L"选用":L"使用中");
          install->click();
          auto& state=view.providers.states[provider.id];
          state={true,"v1.2.3","v1.2.3",1797163200,"2026-12-12T10:00:00Z"};
          view.RefreshVersions();
          valid=valid && called && !install->isEnabled() && install->width()==width &&
              install->text()==t(L"已安装") && dates->text().count("2026")==2;
          state.latest="v1.3.0";
          view.RefreshVersions();
          QApplication::processEvents();
          auto* badge=dialog->findChild<QLabel*>("platform");
          valid=valid && badge && badge->mapTo(dialog,QPoint()).x()==platformColumn[lang];
          valid=valid && install->isEnabled() && install->width()==width && install->text()==t(L"更新");
          if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty())
            dialog->grab().save(folder+"/provider-"+QString::fromLatin1(LanguageCode(lang))+".png");
          state.error="GitHub HTTP 403";
          view.RefreshVersions();
          valid=valid && error->isVisible() && error->text().contains("403");
        }
        dialog->reject();
      });
      view.GamePage(nullptr,reinterpret_cast<quintptr>(app.hwnd),i,app.rows[i],false,false,fixture.root);
      Require(valid,"Provider actions, localized dates and inline errors");
    }
  }
  for(auto lang:{Language::Chinese,Language::Japanese,Language::English}) {
    LibraryRenderer view(lang);
    QString white,ps2,psi,arcade;
    for(size_t i=0;i<LauncherCatalogue().size();++i) {
      const auto id=LauncherCatalogue()[i].id;
      if(id!="garegga" && id!="ketsui" && id!="daioujou" && id!="daioujou-ps2" &&
         id!="esprade" && id!="esprade-arcade" && id!="donpachi" && id!="dodonpachi")continue;
      bool ok=false;
      QTimer::singleShot(60,[&] {
        auto* dialog=view.pageView;
        if(!dialog)return;
        auto* editions=dialog->findChild<QTabBar*>("guideEditions");
        auto* manual=dialog->findChild<QLabel*>("manual");
        auto* area=dialog->findChild<QScrollArea*>("guideScroll");
        ok=manual && editions && area && area->horizontalScrollBar()->maximum()==0;
        if(ok) {
          const auto html=manual->text();
          auto* modes=dialog->findChild<QTabBar*>("guideModes");
          if(id=="daioujou-ps2")ps2=html;
          else if(id=="esprade")psi=html;
          else if(id=="esprade-arcade")arcade=html;
          else if(id=="donpachi" || id=="dodonpachi") {
            if(lang==Language::Japanese)
              ok=modes && modes->tabText(0)=="1周目" && modes->tabText(1)=="2周目";
          } else if(id=="garegga") {
            const bool ja=lang==Language::Japanese;
            auto* tabs=dialog->findChild<QTabBar*>("guideModes");
            ok=tabs && tabs->count()==1 && tabs->isHidden() &&
               html.contains("Normal") && html.contains("Harder") && html.contains("Extended") && html.contains("Special") &&
               html.contains("Homing") && html.contains("Search")
               && html.contains(ja?"グロウスクイード":"Glow Squid")
               && html.contains("Silver Sword") && area->verticalScrollBar()->maximum()>area->height();
            if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty()) {
              area->verticalScrollBar()->setValue(manual->mapTo(area->widget(),QPoint()).y()-10);
              dialog->grab().save(folder+"/garegga-"+QString::fromLatin1(LanguageCode(lang))+".png");
            }
            editions->setCurrentIndex(1);
            ok=ok && editions->tabText(1)=="Premium" && tabs->count()==1 && tabs->isHidden() &&
               manual->text().contains(ja?"ブラストブランチ":"Blast Branch") && !manual->text().contains("Shadow");
          } else {
            ok=html.contains(lang==Language::Chinese?"A机":lang==Language::Japanese?"A-タイプ":"A-Type") &&
               html.contains(lang==Language::Chinese?"B机":lang==Language::Japanese?"B-タイプ":"B-Type");
            if(id=="daioujou") {
              white=html;
              ok=ok && html.contains("<table") && !html.contains("2→4");
              if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty()) {
                area->verticalScrollBar()->setValue(manual->mapTo(area->widget(),QPoint()).y()-10);
                dialog->grab().save(folder+"/dolls-"+QString::fromLatin1(LanguageCode(lang))+".png");
              }
            }
            if(lang==Language::Japanese && id=="ketsui")
              ok=ok && modes && modes->tabText(0)=="1周目" && modes->tabText(1)=="表2周目" && modes->tabText(2)=="裏2周目";
            if(lang==Language::Japanese && id=="daioujou") {
              editions->setCurrentIndex(1);
              ok=ok && modes && modes->tabText(0)=="1周モード" && modes->tabText(1)=="2周モード";
            }
            if(id=="daioujou" && modes) {
              for(int n=0;n<editions->count();++n)if(editions->tabText(n)=="Arrange")editions->setCurrentIndex(n);
              modes->setCurrentIndex(0);
              ok=ok && manual->text().contains("RINNE!") &&
                 manual->text().contains(lang==Language::Chinese?"蜂道具的得分倍率":
                     lang==Language::Japanese?"蜂アイテムの倍率":"bee multiplier");
              modes->setCurrentIndex(1);
              ok=ok && manual->text().contains("TENSEI!") && !manual->text().contains("RINNE!");
            }
            if(lang==Language::Chinese && id=="ketsui")ok=ok && html.contains("同型机") && !html.contains("仿自机");
          }
        }
        if(!ok)fprintf(stderr,"Guide mismatch %s %s\n",std::string(id).c_str(),LanguageCode(lang));
        dialog->reject();
      });
      view.GamePage(nullptr,reinterpret_cast<quintptr>(app.hwnd),i,app.rows[i],false);
      Require(ok,"Ship names, stage routes and platform-specific guide sections");
    }
    Require(!white.isEmpty() && white==ps2,"White Label must have identical guides across ports");
    Require(!psi.isEmpty() && psi==arcade && !psi.contains("先让强化射击"),"ESP Ra.De. arcade guide mismatch");
  }
}
void MainChecks() {
  ScanChecks();
  GamePageChecks();
  ArtworkStateChecks();
  const auto module=GetModuleHandleW(nullptr);
  for(const auto size:{16,20,24,32,40,48,64,128,256}) {
    const auto icon=BrandIcon(module,size);ICONINFO info{};
    Require(GetIconInfo(icon,&info)!=FALSE,"Decode embedded icon size");
    BITMAP bitmap{};const auto okay=GetObjectW(info.hbmColor,sizeof(bitmap),&bitmap);
    if(info.hbmColor)DeleteObject(info.hbmColor);if(info.hbmMask)DeleteObject(info.hbmMask);
    Require(okay && bitmap.bmWidth==size && bitmap.bmHeight==size,"Embedded icon has the wrong size");
  }
  const auto logo_resource=FindResourceW(nullptr,MAKEINTRESOURCEW(cave::launcher::kBrandLogoResource),RT_RCDATA);
  Require(logo_resource!=nullptr,"Missing embedded logo");
  const auto logo_bytes=SizeofResource(nullptr,logo_resource);
  const auto logo_data=static_cast<BYTE*>(LockResource(LoadResource(nullptr,logo_resource)));
  std::ifstream logo_file(fs::path(CAVE_TEST_SOURCE_ROOT)/"launcher/branding/evac-logo.png",std::ios::binary);
  const std::string logo_source{std::istreambuf_iterator<char>(logo_file),{}};
  Require(logo_data && logo_bytes==logo_source.size() && std::memcmp(logo_data,logo_source.data(),logo_bytes)==0,
          "Embedded logo differs from the authored asset");
  {
    const auto image=QImage::fromData(logo_data,logo_bytes).convertToFormat(QImage::Format_ARGB32);
    Require(!image.isNull(),"Decode the embedded logo");
    const auto width=image.width(),height=image.height();
    const std::span pixels(image.constBits(),size_t(image.sizeInBytes()));
    size_t transparent{},foreground{};for(size_t index=3;index<pixels.size();index+=4) {transparent+=pixels[index]==0;foreground+=pixels[index]>=240;}
    Require(pixels[3]==0 && transparent>size_t(width)*height/10 && foreground>size_t(width)*height/10,
            "Logo is not a transparent foreground cutout");
  }
  Fixture fixture;
  const std::string before="\xef\xbb\xbf; preserve comment\r\n[collection]\r\nconfig_version=1\r\nlanguage=zh\r\nlauncher_layout=banner\r\n"
      "[display]\r\nfullscreen=true\r\n[community]\r\nnickname=Baseline\r\n"
      "[game.futari.display]\r\nfullscreen=true\r\n[future]\r\nkey=preserved\r\n";
  Write(fixture.root/"config.ini",before);
  {
    Frame frame(fixture.root);auto& app=frame.app;
    Require(!fs::exists(fixture.root/"config.ini") && Ini::ReadText(ConfigPath(fixture.root))==before,"Real app startup did not preserve migration bytes");
    for(const auto dimensions:std::array{std::pair{685.f,520.f},std::pair{720.f,520.f},std::pair{1080.f,900.f}}) {
      app.layout.width=dimensions.first;app.layout.height=dimensions.second;
      const auto brand=app.layout.brand();
      Require(app.layout.nickname().bottom==brand.bottom && app.layout.save().bottom==brand.bottom,
              "Nickname controls must bottom-align with the logo");
      Require(app.layout.header()-brand.bottom==24,"Unexpected spacing between the logo and cover grid");
      Require(brand.right<app.layout.update_badge().left,"Logo overlaps toolbar");
      const std::array controls{app.layout.settings_button(),app.layout.language_button(),app.layout.hidden_games(),app.layout.theme_button(),app.layout.big_picture_button()};
      for(size_t i=0;i<controls.size();++i) {
        const auto r=controls[i];
        Require(r.bottom<app.layout.nickname().top && r.top>=0 && r.right-r.left==34 && (!i || r.right<controls[i-1].left),"Toolbar bounds");
      }
      Require(!(GetWindowLongPtrW(app.fullscreen_control,GWL_STYLE)&WS_VISIBLE),"Resolution belongs in settings");
      for(const auto index:{1u,2u,3u,0u}) {
        app.SelectLanguage(index);
        Require(language==cave::launcher::kLanguageChoices[index],"Mouse handler selected the wrong language");
        Require(cave::launcher::ReadLanguage(Ini::Load(ConfigPath(fixture.root)))==language,"Language choice was not persisted");
        Require(ControlText(app.save_control)==T(L"保存"),"Language did not update native controls");
      }
    }
    SetWindowTextW(app.nickname_control,L"Draft-友人");
    Require(app.preferences_dirty,"Native edit notification did not mark preferences dirty");
    app.SelectLanguage(1);
    Require(ControlText(app.nickname_control)==L"Draft-友人" && app.preferences_dirty,"Language switch discarded unsaved nickname");
    Require(ResolveSharedSettings(Ini::Load(ConfigPath(fixture.root))).nickname=="Baseline","Language switch silently saved nickname");
    const auto saved=Ini::ReadText(ConfigPath(fixture.root));app.busy=true;
    frame.Click(app.layout.language_button());app.busy=false;
    Require(language==Language::English && Ini::ReadText(ConfigPath(fixture.root))==saved,"Busy language switch changed config");
    QTimer::singleShot(60,[]{
      if(auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
        menu->setActiveAction(menu->actions().at(2));
        QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QApplication::sendEvent(menu,&enter);
      }
    });
    app.focus=10;App::Window(app.hwnd,WM_KEYDOWN,VK_RETURN,0);
    Require(language==Language::Japanese,"Keyboard activation did not select JP");
    const auto display=std::find(app.display_choices.begin(),app.display_choices.end(),DisplaySelection{false,1280,720});
    Require(display!=app.display_choices.end(),"1280x720 display choice is missing");
    SendMessageW(app.fullscreen_control,CB_SETCURSEL,WPARAM(std::distance(app.display_choices.begin(),display)),0);
    nickname_responses.push_back(IDYES);
    App::Window(app.hwnd,WM_COMMAND,MAKEWPARAM(kSaveControl,BN_CLICKED),0);frame.Settle();
    const auto settings=ResolveSharedSettings(Ini::Load(ConfigPath(fixture.root)));
    Require(settings.nickname=="Draft-友人" && !settings.fullscreen,"Save handler did not persist quick settings");
    Require(cave::launcher::ReadLanguage(Ini::Load(ConfigPath(fixture.root)))==Language::Japanese,"Quick settings overwrote language");
    Require(ResolveSettings(Ini::Load(ConfigPath(fixture.root)),"futari").fullscreen,"UI save changed game-specific override");
    Require(Ini::ReadText(ConfigPath(fixture.root)).find("key=preserved\r\n")!=std::string::npos,"UI save lost unknown text");
    bool visited=false;
    QTimer::singleShot(100,[&]{
      auto* page=app.renderer.pageView;
      if(!page)return;
      auto* nav=page->findChild<QButtonGroup*>();
      auto* note=page->findChild<QPlainTextEdit*>("feedbackText");
      auto* resolution=page->findChild<QComboBox*>("launchResolution");
      auto* stack=page->findChild<QStackedWidget*>();
      auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");
      visited=nav && note && resolution && resolution->findText("1280 × 800",Qt::MatchStartsWith)>0 && stack;
      visited=visited && page->findChild<QLabel*>("path.provider.eandis.sdoj.data_dir")
              && !page->findChild<QLabel*>("path.provider.cerroverb.futari.data_dir")
              && !page->findChild<QLabel*>("path.provider.cerroverb.espgaluda2.data_dir");
      for(int n=0;visited && n<stack->count();++n) {
        nav->button(n)->click();
        QApplication::processEvents();
        visited=stack->currentIndex()==n;
        if(!folder.isEmpty())page->grab().save(folder+"/settings-"+QString::number(n)+".png");
      }
      if(visited) {
        auto* submit=page->findChild<QPushButton*>("submit");
        note->setPlainText("   ");
        visited=!submit->isEnabled();
        note->setPlainText("test");
        visited=visited && submit->isEnabled();
        nav->button(2)->click();
        for(auto* btn:page->findChildren<QPushButton*>())if(btn->text()=="設定ファイルを開く"){btn->click();visited=visited && page->isVisible();break;}
      }
      page->reject();
    });
    frame.Click(app.layout.settings_button());
    Require(visited && !opened_paths.empty() && opened_paths.back()==fixture.root/"user-data/config.ini","Embedded settings or feedback validation failed");
    app.SelectLanguage(0);
    QTimer::singleShot(70,[&]{
      auto* page=app.renderer.pageView;
      if(!page)return;
      auto* nav=page->findChild<QButtonGroup*>();
      auto* resolution=page->findChild<QComboBox*>("launchResolution");
      auto* local=page->findChild<QComboBox*>("game.futari.display.resolution");
      auto* apply=page->findChild<QPushButton*>("primary");
      if(!nav || !resolution || !local || !apply){page->reject();return;}
      const auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");
      resolution->setCurrentIndex(resolution->findText("1920 × 1200",Qt::MatchStartsWith));
      if(local->currentIndex()!=1){page->reject();return;}
      for(int i=0;i<nav->buttons().size();++i) {
        nav->button(i)->click();
        QApplication::processEvents();
        if(!folder.isEmpty())page->grab().save(folder+"/zh-settings-"+QString::number(i)+".png");
        if(i==1) {
          const auto tabs=page->findChildren<QPushButton*>("inputTab");
          if(tabs.size()!=2 || !tabs[0]->isChecked() || tabs[1]->isChecked()){page->reject();return;}
          tabs[1]->click();
          tabs[1]->click(); // Clicking the active tab must not deselect it.
          if(tabs[0]->isChecked() || !tabs[1]->isChecked()){page->reject();return;}
          if(!folder.isEmpty())tabs[1]->grab().save(folder+"/input-controller.png");
          tabs[0]->click();
          if(!tabs[0]->isChecked() || tabs[1]->isChecked()){page->reject();return;}
        }
      }
      nav->button(0)->click();
      if(!folder.isEmpty()) {
        for(auto* area:page->findChildren<QScrollArea*>())if(area->isAncestorOf(local)){
          area->ensureWidgetVisible(local,0,110);
          QApplication::processEvents();
          page->grab().save(folder+"/zh-display-list.png");
        }
      }
      apply->click();
      if(page->isVisible())page->reject();
    });
    app.OpenSettings();
    auto changed=Ini::Load(ConfigPath(fixture.root));
    Require(ResolveSharedSettings(changed).window_height==1200 && ResolveSettings(changed,"futari").fullscreen &&
            changed.Get("future","key"),"Saving 16:10 lost unrelated overrides");
    app.SelectLanguage(2);
    const auto text=Ini::ReadText(ConfigPath(fixture.root));
    App::Window(app.hwnd,WM_KEYDOWN,VK_F5,0);frame.Settle();
    Require(language==Language::Japanese && ControlText(app.nickname_control)==L"Draft-友人" && Ini::ReadText(ConfigPath(fixture.root))==text,"Refresh changed saved preferences");
    const auto resource=FindResourceW(nullptr,MAKEINTRESOURCEW(cave::launcher::kCoverArtwork[3].resource),RT_RCDATA);
    Require(resource!=nullptr,"Missing SDOJ resource");
    const auto count=SizeofResource(nullptr,resource);const auto data=LockResource(LoadResource(nullptr,resource));
    std::ifstream file(fs::path(CAVE_TEST_SOURCE_ROOT)/"launcher/assets/covers/sdoj.jpg",std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(file),{}};
    Require(data && count==source.size() && std::memcmp(data,source.data(),count)==0,"Embedded SDOJ picture differs from authored asset");
  }
  Restart(fixture.root,L"ja",L"Draft-友人");
  for(const auto index:{1u,0u}) {
    {Frame frame(fixture.root);frame.app.SelectLanguage(index);}
    Restart(fixture.root,index==1?L"en":L"zh",L"Draft-友人");
  }
  Require(unexpected_dialogs==0 && opened_paths.size()==1,"Unexpected shell or dialog side effects");
  SelectionChecks();
  WindowSizeChecks();
  {
    Fixture fixture;
    for(const auto extent : {std::pair{1280.f,720.f},std::pair{640.f,480.f},std::pair{480.f,640.f},std::pair{1440.f,2560.f}}) {
      const BigPictureLayout view{extent.first,extent.second,12,6};
      for(size_t i=view.First();i<view.Last();++i) {
        const auto card=view.Card(i);
        Require(card.left>=0 && card.right<=view.width && card.top>=0 &&
            card.bottom<=view.height-119*view.Scale(),"Big Picture cover overlaps the window or controls");
        const auto narrow=view.Cover(i,0.70f),wide=view.Cover(i,0.806f);
        Require(std::abs(narrow.top-wide.top)<0.01f && std::abs(narrow.bottom-wide.bottom)<0.01f &&
            narrow.left>wide.left && narrow.right<wide.right,
            "Big Picture covers with different proportions must share top and bottom edges");
      }
      if(view.Portrait()) {
        const auto first=view.Card(view.First()),right=view.Card(view.First()+1),below=view.Card(view.First()+2);
        Require(view.PageSize()==4 && first.right<right.left && first.bottom<below.top && first.left==below.left,
                "Portrait Big Picture did not show a two-by-two grid");
        Require(view.Move(MenuKey::Up)==4 && view.Move(MenuKey::Down)==8 &&
                view.Move(MenuKey::Left)==3 && view.Move(MenuKey::Right)==7,
                "Portrait Big Picture did not navigate rows, columns, and adjacent pages");
      } else
        Require(view.Move(MenuKey::Left)==5 && view.Move(MenuKey::Right)==7 &&
                view.Move(MenuKey::Up)==6-view.Columns() && view.Move(MenuKey::Down)==6+view.Columns(),
                "Horizontal Big Picture did not keep its existing navigation");
    }
    const BigPictureLayout first_page{480,640,13,2}, before_last_page{480,640,13,11}, last_page{480,640,13,12};
    Require(first_page.Move(MenuKey::Left)==2 && before_last_page.Move(MenuKey::Right)==12 &&
            last_page.Move(MenuKey::Right)==12 && last_page.Move(MenuKey::Left)==9,
            "Portrait paging must stop at the library ends and select an available game on an incomplete page");
    Write(ConfigPath(fixture.root),"[collection]\ncheck_for_updates=false\nbig_picture_layout=horizontal\n");
    Frame frame(fixture.root,"futari");
    RECT client{};GetClientRect(frame.app.hwnd,&client);
    App::Window(frame.app.hwnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(client.right,client.bottom));
    frame.Click(frame.app.layout.big_picture_button());
    Require(frame.app.BigPicture() && (GetWindowLongPtrW(frame.app.hwnd,GWL_STYLE)&WS_POPUP),
        "Big Picture entry did not open a full-screen window");
    const auto before=frame.app.VisiblePosition().value();
    App::Window(frame.app.hwnd,WM_KEYDOWN,VK_RIGHT,0);
    Require(frame.app.VisiblePosition()==before+1,"Big Picture input did not move game focus");
    frame.app.big_picture_mode=cave::launcher::ReadBigPictureMode(Ini::Parse("[collection]\nbig_picture_layout=vertical\n"));
    App::Window(frame.app.hwnd,WM_KEYDOWN,VK_RIGHT,0);
    Require(frame.app.BigView().Page()==1 && frame.app.VisiblePosition()==before+4,
            "Right from the right column did not select the same row on the next portrait page");
    App::Window(frame.app.hwnd,WM_KEYDOWN,VK_LEFT,0);
    Require(frame.app.BigView().Page()==0 && frame.app.VisiblePosition()==before+1,
            "Left from the left column did not select the same row on the previous portrait page");
    App::Window(frame.app.hwnd,WM_KEYDOWN,VK_DOWN,0);
    Require(frame.app.BigView().PageSize()==4 && frame.app.VisiblePosition()==before+3,
            "Portrait Big Picture did not select the next row with Down");
    App::Window(frame.app.hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0);
    Require(frame.app.VisiblePosition()==before+1,"Vertical Big Picture did not follow the mouse wheel");
    App::Window(frame.app.hwnd,WM_KEYDOWN,VK_RETURN,0);
    Require(!frame.app.work && !frame.app.child,"Big Picture began launching missing game data");
    App::Window(frame.app.hwnd,WM_KEYDOWN,VK_ESCAPE,0);
    Require(frame.app.menu_open,"Big Picture Back did not open the exit menu");
    App::Window(frame.app.hwnd,WM_KEYDOWN,VK_RETURN,0);
    Require(!frame.app.BigPicture() && (GetWindowLongPtrW(frame.app.hwnd,GWL_STYLE)&WS_OVERLAPPEDWINDOW),
        "Big Picture exit did not restore the desktop layout");
    Require(frame.app.VisiblePosition()==before+1,"Returning to desktop lost game focus");
  }
  CoverLayoutChecks();
  NicknameWarningChecks();
  NicknameAlignmentChecks();
  PreferenceRepaintChecks();
  FooterHoverChecks();
  InputBindingChecks();
  BigPictureBindingChecks();
  ExternalExitCleanupChecks();
  DirectGameExitChecks();
  DisplayDropdownChecks();
  GameLibraryChecks();
  GameExitChecks();
  ExternalLauncherControlsChecks();
  DragCancelChecks();
  InstanceChecks();
  UpdateChecks();
}
}
// Exercise the actual modal settings page, including its draft and Save path.
void CheckResetAndSwapDialog(HWND owner,const fs::path& root) {
  std::wstring before,after,keyboard_before,keyboard_after,controller_after,state_keyboard_after,state_controller_after;
  QTimer::singleShot(80,[&] {
    auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if(!dialog){QApplication::exit(1);return;}
    const auto binding=[&](const QString& action) {
      const auto* table=dialog->findChild<QTableWidget*>();
      if(table)for(int row=0;row<table->rowCount();++row)
        if(table->item(row,0)->text()==action)return table->item(row,1)->text().toStdWString();
      return std::wstring{};
    };
    const auto click=[&](const QString& text) {
      for(auto* button:dialog->findChildren<QAbstractButton*>())
        if(button->text()==text){button->click();return true;}
      return false;
    };
    keyboard_before=binding("Exit game");
    click("Reset to defaults");
    keyboard_after=binding("Exit game");
    state_keyboard_after=binding("PS2 save state menu");
    click("Controller / stick");
    controller_after=binding("Exit game");
    state_controller_after=binding("PS2 save state menu");
    for(auto* combo:dialog->findChildren<QComboBox*>()) {
      if(!combo->isVisible())continue;
      const int row=combo->findText(QStringLiteral("1P · "),Qt::MatchStartsWith);
      if(row<0)continue;
      before=combo->itemText(row).toStdWString();
      click("Swap 1P / 2P");
      after=combo->itemText(row).toStdWString();
      break;
    }
    if(!after.empty())click("Save");
    if(dialog->isVisible())dialog->reject();
  });
  const bool saved=cave::launcher::controls::Show(owner,root,FindGame("futari"),Language::English);
  Require(saved && before.starts_with(L"1P · ") && after.starts_with(L"2P · ") &&
          before.substr(2)==after.substr(2),"Swap kept the selected device but did not update its player label");
  Require(LoadSettings(ConfigPath(root),"futari").swap_players,"Reopening saved settings lost the controller order");
  Require(keyboard_before==L"F12" && keyboard_after==L"—" && controller_after==L"—",
          "Reset to defaults did not show empty exit bindings on both Controls tabs");
  Require(state_keyboard_after==L"F5" && state_controller_after==L"—","PS2 save state defaults must be F5 and unbound");
  const auto cleared=ReadGameExitShortcuts(Ini::Load(ConfigPath(root)),root,"futari");
  Require(cleared.keyboard==ExitKeys{} && cleared.buttons.empty() && cleared.controller_bindings.empty(),
          "Saving reset bindings revived a custom or legacy exit shortcut");
}

void MenuControllerChecks() {
  Fixture fixture;
  Write(ConfigPath(fixture.root),"[collection]\ncheck_for_updates=false\n");
  Frame frame(fixture.root,"futari");
  auto& app=frame.app;
  const auto tick=[&]{App::Window(app.hwnd,WM_TIMER,kMenuControllerTimer,0);};
  Require(app.menu_controller && !app.BigPicture(),"SDL3 menu input did not start in desktop mode");
  Require(SDL_InitSubSystem(SDL_INIT_GAMEPAD),"Keep the virtual input subsystem alive for detach");
  SDL_VirtualJoystickDesc descriptor{};
  descriptor.version=sizeof(descriptor);
  descriptor.type=SDL_JOYSTICK_TYPE_ARCADE_STICK;
  descriptor.nbuttons=7;
  descriptor.nhats=1;
  descriptor.name="EVAC Test Arcade Stick";
  update_foreground=app.hwnd;
  const auto select=[&](const SDL_VirtualJoystickDesc& info) {
    const auto id=SDL_AttachVirtualJoystick(&info);
    Require(id!=0,"Attach virtual controller");
    auto* joystick=SDL_OpenJoystick(id);
    Require(joystick!=nullptr,"Open virtual controller");
    std::this_thread::sleep_for(std::chrono::milliseconds(375));
    tick();
    return std::pair{id,joystick};
  };
  const auto [first,stick]=select(descriptor);
  SDL_VirtualJoystickDesc gamepad_descriptor{};
  gamepad_descriptor.version=sizeof(gamepad_descriptor);
  gamepad_descriptor.type=SDL_JOYSTICK_TYPE_GAMEPAD;
  gamepad_descriptor.nbuttons=SDL_GAMEPAD_BUTTON_COUNT;
  gamepad_descriptor.button_mask=(1u<<SDL_GAMEPAD_BUTTON_COUNT)-1;
  gamepad_descriptor.name="EVAC Test Gamepad";
  const auto [gamepad_id,gamepad]=select(gamepad_descriptor);
  app.layout.width=720;
  app.layout.height=520;
  const auto initial=app.VisiblePosition().value();
  Require(SDL_SetJoystickVirtualHat(stick,0,SDL_HAT_DOWN),"Press arcade stick Down");
  tick();
  const auto second_row=initial+app.layout.columns();
  Require(app.VisiblePosition()==second_row && app.layout.scroll>0 && !app.work,
          "Desktop controller did not scroll to the next cover row using the library snapshot");
  // The first selection can take longer than the stick's repeat delay.
  // Test two discrete moves here. Big Picture below also covers a held stick.
  Require(SDL_SetJoystickVirtualHat(stick,0,SDL_HAT_CENTERED),"Release arcade stick Down");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_DPAD_RIGHT,true),"Press gamepad Right");
  tick();
  Require(app.VisiblePosition()==second_row+1,"Desktop controller did not select the adjacent cover");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_DPAD_RIGHT,false),"Release gamepad Right");
  tick();
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_SOUTH,true),"Press gamepad Confirm");
  tick();
  Require(!app.work && !app.child,"Desktop controller tried to launch a game with missing data");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_SOUTH,false),"Release gamepad Confirm");
  tick();

  app.EnsureVisible();
  const auto grid_position=app.VisiblePosition();
  update_foreground=app.nickname_control;
  Require(SDL_SetJoystickVirtualHat(stick,0,SDL_HAT_UP),"Hold arcade stick Up while launcher is inactive");
  tick();
  update_foreground=app.hwnd;
  tick();
  Require(app.VisiblePosition()==grid_position,"Held direction moved the grid when launcher regained focus");
  Require(SDL_SetJoystickVirtualHat(stick,0,SDL_HAT_CENTERED),"Release arcade stick Up");
  tick();
  Require(SDL_SetJoystickVirtualHat(stick,0,SDL_HAT_UP),"Press arcade stick Up in the grid");
  tick();
  Require(app.VisiblePosition()==grid_position.value()-app.layout.columns(),"The grid did not move by one row");

  app.child.emplace();
  app.active_game=Catalogue()[app.selected].id;
  const auto game=app.selected;
  tick();
  App::Window(app.hwnd,WM_TIMER,kChildTimer,0);
  tick();
  Require(!app.child && app.selected==game,"Returning from a game lost the selected title");
  Require(SDL_SetJoystickVirtualHat(stick,0,SDL_HAT_CENTERED),"Release arcade stick after the game");
  tick();

  app.SetBigPicture(true);
  tick();
  const size_t selection=app.selected;
  bool opened=false;
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_WEST,true),"Press X for details");
  QTimer::singleShot(120,[&]{
    if(!app.renderer.pageView)return;
    SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_WEST,false);tick();
    SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_EAST,true);tick();
    opened=!app.renderer.pageView->isVisible();
    if(!opened)app.renderer.pageView->reject();
  });
  tick();
  Require(opened && app.BigPicture() && !app.menu_open && !app.child && app.selected==selection,
          "X and B should open and leave details without launching or changing focus");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_EAST,false),"Release B after details");
  tick();
  Require(SDL_SetJoystickVirtualHat(stick,0,SDL_HAT_RIGHT),"Set virtual stick direction");
  tick();
  Require(app.selected!=selection,"SDL arcade stick did not move the Big Picture focus");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_DPAD_LEFT,true),"Press the second device's D-pad");
  tick();
  Require(app.selected==selection,"Second controller did not move focus while the first was held");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_DPAD_LEFT,false),"Release the second device's D-pad");
  SDL_CloseJoystick(stick);
  Require(SDL_DetachVirtualJoystick(first),"Detach virtual arcade stick");

  const auto [second,reconnected]=select(descriptor);
  Require(SDL_SetJoystickVirtualButton(reconnected,1,true),"Set virtual Back button");
  tick();
  Require(app.menu_open,"Reconnected SDL controller could not open the exit menu");
  Require(SDL_SetJoystickVirtualButton(reconnected,1,false),"Release virtual Back button");
  tick();
  Require(SDL_SetJoystickVirtualButton(reconnected,0,true),"Set virtual Confirm button");
  tick();
  Require(!app.BigPicture() && app.menu_controller && app.selected==selection,
          "SDL controller did not return to desktop with the current game selected");

  const auto devices=cave::launcher::controls::InputDevices().List();
  const auto arcade=std::ranges::find(devices,second,&cave::launcher::controls::InputDevices::Device::id);
  Require(arcade!=devices.end(),"Read virtual arcade stick GUID");
  Write(ConfigPath(fixture.root),"[controller]\n"+arcade->guid+"=start:b0,dpup:h0.1,\n"
      "[game.futari.controller]\n"+arcade->guid+"=start:b6,dpup:h0.1,\n");
  app.ReloadPreferences();
  app.SetBigPicture(true);
  Require(SDL_SetJoystickVirtualButton(reconnected,0,false),"Release arcade button before remapping");
  tick();
  App::Window(app.hwnd,WM_KEYDOWN,VK_ESCAPE,0);
  Require(app.menu_open,"Open Big Picture menu for the shared Start binding");
  Require(SDL_SetJoystickVirtualButton(reconnected,6,true),"Press per-game Start");
  tick();
  Require(app.menu_open && app.BigPicture(),"Big Picture used the in-game override");
  Require(SDL_SetJoystickVirtualButton(reconnected,6,false),"Release per-game Start");
  tick();
  Require(SDL_SetJoystickVirtualButton(reconnected,0,true),"Press shared Start");
  tick();
  Require(!app.BigPicture(),"Big Picture ignored the shared controller Start binding");
  auto shortcuts=ReadGameExitShortcuts(Ini::Load(ConfigPath(fixture.root)),fixture.root,"futari");
  Require(SDL_SetJoystickVirtualButton(reconnected,0,false),"Release arcade stick Confirm");
  const auto poll=[&]{return app.menu_controller->PollGameExit(shortcuts);};
  Require(!poll(),"Idle controllers requested an exit");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_START,true) && SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_DPAD_UP,true) &&
          !poll(),"Unconfigured gamepad buttons closed the game");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_START,false) && SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_DPAD_UP,false) &&
          !poll(),"Releasing unbound buttons closed the game");
  Require(SDL_SetJoystickVirtualHat(reconnected,0,SDL_HAT_UP) && !poll() && SDL_SetJoystickVirtualButton(reconnected,6,true) && !poll(),
          "Up and Start closed the game on an unconfigured arcade stick");
  Require(SDL_SetJoystickVirtualButton(reconnected,6,false) && SDL_SetJoystickVirtualHat(reconnected,0,SDL_HAT_CENTERED) && !poll(),"Release unbound stick inputs");
  auto explicit_chord=Ini::ReadText(ConfigPath(fixture.root))+"\n[collection]\nbig_picture_exit_buttons=Start + Up\n";
  Write(ConfigPath(fixture.root),explicit_chord);
  shortcuts=ReadGameExitShortcuts(Ini::Load(ConfigPath(fixture.root)),fixture.root,"futari");
  Require(SDL_SetJoystickVirtualHat(reconnected,0,SDL_HAT_UP) && SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_START,true),"Hold one half of the exit shortcut on each controller");
  Require(!poll(),"Two controllers combined into one exit shortcut");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_DPAD_UP,true),"Complete the exit shortcut on the gamepad");
  Require(poll() && !poll(),"Gamepad shortcut did not trigger immediately or repeated while held");
  Require(SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_START,false) && SDL_SetJoystickVirtualButton(gamepad,SDL_GAMEPAD_BUTTON_DPAD_UP,false),"Release gamepad exit buttons");
  Require(SDL_SetJoystickVirtualButton(reconnected,0,true),"Hold the globally mapped arcade Start button");
  Require(!poll(),"Arcade shortcut ignored the per-game mapping");
  Require(SDL_SetJoystickVirtualButton(reconnected,0,false) && SDL_SetJoystickVirtualButton(reconnected,6,true),"Hold the game's arcade Start button");
  Require(poll() && !poll(),"Explicit Up then Start did not exit exactly once");
  Require(SDL_SetJoystickVirtualHat(reconnected,0,SDL_HAT_CENTERED) && !poll(),"Start alone triggered a configured chord");
  Require(SDL_SetJoystickVirtualHat(reconnected,0,SDL_HAT_UP) && poll() && !poll(),"Explicit Start then Up did not exit exactly once");

  Write(ConfigPath(fixture.root),"[game_exit_controller]\n"+arcade->guid+"=b0,b1\n");
  const auto recorded=ReadGameExitShortcuts(Ini::Load(ConfigPath(fixture.root)),fixture.root,"futari");
  app.menu_controller->ResetGameExit();
  Require(SDL_SetJoystickVirtualButton(reconnected,6,false) && SDL_SetJoystickVirtualButton(reconnected,1,true),"Hold the second button in the custom chord");
  Require(!app.menu_controller->PollGameExit(recorded),"Physical binding inherited an unrelated held direction");
  Require(SDL_SetJoystickVirtualButton(reconnected,0,true) && app.menu_controller->PollGameExit(recorded),"The recorded controller chord did not take effect");
  Require(SDL_SetJoystickVirtualButton(reconnected,1,false) && !app.menu_controller->PollGameExit(recorded),"Releasing a custom chord requested another exit");
  Require(SDL_SetJoystickVirtualButton(reconnected,1,true) && app.menu_controller->PollGameExit(recorded),"The other order of a custom chord did not exit");

  Write(ConfigPath(fixture.root),"[game_exit_controller]\n"+arcade->guid+"=b1\n");
  const auto single=ReadGameExitShortcuts(Ini::Load(ConfigPath(fixture.root)),fixture.root,"futari");
  app.menu_controller->ResetGameExit();
  Require(!app.menu_controller->PollGameExit(single),"Held single controller exit fired before release");
  Require(SDL_SetJoystickVirtualButton(reconnected,1,false) && !app.menu_controller->PollGameExit(single),"Release of the exit input closed the game");
  Require(SDL_SetJoystickVirtualButton(reconnected,1,true) && app.menu_controller->PollGameExit(single) && !app.menu_controller->PollGameExit(single),
          "A single controller input did not exit exactly once");

  SDL_CloseJoystick(reconnected);
  Require(SDL_DetachVirtualJoystick(second),"Detach reconnected controller");
  const auto [twin_id,twin]=select(gamepad_descriptor);
  Write(ConfigPath(fixture.root),"[collection]\ngame_exit_key=F12\nbig_picture_exit_key=Esc\nbig_picture_exit_buttons=Start + Up\n"
        "[game_exit_controller]\n"+arcade->guid+"=b1\n");
  CheckResetAndSwapDialog(app.hwnd,fixture.root);
  SDL_CloseJoystick(twin);
  Require(SDL_DetachVirtualJoystick(twin_id),"Detach second gamepad after saving player order");
  SDL_CloseJoystick(gamepad);
  Require(SDL_DetachVirtualJoystick(gamepad_id),"Detach virtual gamepad");
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
  update_foreground=nullptr;
}

void CheckSdojReplayActions(const fs::path& root) {
  Frame frame(root,"sdoj");
  auto& app=frame.app;
  for(bool eandis:{true,false}) {
    bool online=false,offline=false;
    int ticks=0;
    QTimer timer;
    QObject::connect(&timer,&QTimer::timeout,[&]{
      auto* page=app.renderer.pageView;
      if(!page)return;
      auto* tabs=page->findChild<QTabBar*>("openRankings");
      auto* local=page->findChild<QPushButton*>("localReplays");
      if(!tabs || !local || ++ticks>120){page->reject();return;}
      tabs->setCurrentIndex(1);
      if(!local->isEnabled())return;
      auto* play=page->findChild<QPushButton*>("playReplay");
      if(!play)return;
      const bool correct=play->isEnabled()!=eandis && (!eandis || play->toolTip().contains("EVAC"));
      if(local->isChecked()) {
        offline=correct && page->findChild<QPushButton*>("verifyReplay");
        local->click();
        page->reject();
      } else if(!online) {
        auto* download=page->findChild<QPushButton*>("downloadReplay");
        if(!correct || !download || !download->isEnabled()){page->reject();return;}
        online=true;
        download->click();
      } else local->click();
    });
    timer.start(50);
    app.renderer.GamePage(nullptr,reinterpret_cast<quintptr>(app.hwnd),app.selected,app.rows[app.selected],eandis,false,root);
    Require(online && offline,"Replay controls must match the selected SDOJ build online and offline");
  }
}

void CommunityChecks(const std::string& url) {
  Require(url.starts_with("http://127.0.0.1:"),"Test requires a loopback endpoint");
  Fixture fixture;
  Write(fixture.root/"user-data/config.ini","[collection]\nlanguage=zh\ncheck_for_updates=false\nprovider_catalogue="+url+
        "/directory\n[community]\nenabled=true\nendpoint="+url+"\n");
  Require(RefreshCatalogue(fixture.root,true).get()==CatalogueStatus::Updated,"Catalogue update");
  Require(RefreshCatalogue(fixture.root,true).get()==CatalogueStatus::Failed,"Broken catalogue was accepted");
  nativeRegistry=ReadRegistry(fixture.root,Catalogue());
  Require(nativeRegistry.Find("demo-test")!=nullptr,"Offline catalogue was lost");
  const auto& game=FindLauncherGame("demo-test");
  Write(fixture.root/"external/test-app/test.exe","fixture");
  Write(fixture.root/"external/test-app/roms/test.zip","fixture");
  auto ini=Ini::Load(ConfigPath(fixture.root));
  auto* provider=NativeChoice(nativeRegistry.providers,ini,game.id,true);
  Require(provider,"Missing registered Windows provider");
  const auto plan=PrepareNativeWindows(*provider,fixture.root,ini,"default",{});
  Require(plan.executable.filename()=="test.exe" && evac::Json::parse(plan.community_context).at("endpoint")==url,
          "Registered Windows provider not launchable");
  Require(evac::Json::parse(ProviderCommunity(*provider,Ini::Parse("[community]\nenabled=false\n"))).size()==2,
          "Disabled service exposed nickname or endpoint");
  Require(provider->saveFormat=="demo-save-v1" && nativeRegistry.Find("demo-test")->tips.at(0).text.at("en")=="Demo guide",
          "Provider formats and system tips");
  evac::Client demo(url,provider->leaderboard,provider->protocol,provider->replayFormat);
  Require(demo.DownloadReplay(demo.Leaderboard(100).at("rows").at(0)).size()==11,"Custom protocol replay");
  for(const auto* id:{"futari","espgaluda2","sdoj","guwange","ketsui","garegga","esprade","feveron","daioujou"}) {
    evac::Client api(url,id);
    auto board=api.Boards().at(0);
    bool ps4=board.contains("id");
    auto page=api.Leaderboard(board.at(ps4?"id":"view").get<int>());
    auto row=page.at(ps4?"entries":"rows").at(0);
    auto bytes=api.DownloadReplay(row);
    Require(std::string(bytes.begin(),bytes.end())=="test-replay","Downloaded replay differs");
    auto score=api.SubmitScore({{ps4?"board":"view",1},{"score","12345"}});
    Require(score.at("ok")==true,"Score receipt");
    auto receipt=api.UploadReplay({{"format",evac::Client::ReplayFormat(id)}},bytes);
    Require(receipt.at("ok")==true,"Upload failed");
    row[ps4?"entry_id":"replay_id"]=std::string(32,'b');
    bool rejected=false;
    try {(void)api.DownloadReplay(row);}catch(const std::exception&){rejected=true;}
    Require(rejected,"Replay integrity failure was ignored");
    QScrollArea host;
    QWidget panel;
    auto* layout=new QVBoxLayout(&panel);
    AddRankings(layout,nullptr,fixture.root,id,Language::Chinese,nullptr,&host,layout);
    for(int i=0;i<300 && !panel.findChild<QLabel*>("scoreShip");++i) {
      QApplication::processEvents();
      Sleep(10);
    }
    const auto names=panel.findChildren<QLabel*>("scoreShip");
    const std::map<std::string,QString> expected{
      {"garegga","Miyamoto"},{"ketsui","Type B"},{"daioujou","B · Leinyan"},
      {"esprade","J-B"},{"feveron","Type B"},{"futari","Reco Normal"},
      {"guwange","Kosame"},{"espgaluda2","Tateha"},{"sdoj","Saya · Shot"}};
    Require(names.size()==4 && names[0]->text()==expected.at(id),id);
    const auto stages=panel.findChildren<QLabel*>("scoreStage");
    const std::map<std::string,QString> progress{
      {"garegga","7"},{"ketsui","2-ALL"},{"daioujou","2-1"},{"esprade","ALL"},
      {"feveron","3"},{"futari","ALL"},{"guwange","ALL"},{"espgaluda2","6"},{"sdoj","1"}};
    Require(stages.size()==4 && stages[0]->text()==progress.at(id) && stages[2]->text()=="—",id);
    if(ps4) {
      const std::map<std::string,QString> replayStages{
        {"garegga","ALL"},{"ketsui","2-ALL"},{"daioujou","2-ALL"},{"esprade","1"},{"feveron","ALL"}};
      Require(stages[3]->text()==replayStages.at(id),"Replay stage takes priority");
    }
    if(ps4)Require(names[1]->text()!="—" && names[2]->text()=="—" &&
                   names[3]->text()==names[1]->text(),"PS4 selector validation");
    if(std::string_view(id)=="ketsui") {
      Require(stages[1]->text()=="1-ALL","Ketsui first loop clear");
      auto* modes=panel.findChild<QTabBar*>("boardModes");
      auto* groups=panel.findChild<QTabBar*>("boardDifficulty");
      auto* ships=panel.findChild<QTabBar*>("boardShips");
      Require(modes->count()==2 && modes->tabText(0)=="Arcade" && groups->count()==3 &&
              groups->tabText(0)=="总榜" && groups->tabText(1)=="表二周" && groups->tabText(2)=="里二周" &&
              ships->count()==3 && ships->tabText(2)=="Type B","Arcade board grouping");
      auto waitBoard=[&](QString title) {
        for(int i=0;i<300;++i) {
          QApplication::processEvents();
          for(auto* cell:panel.findChildren<QLabel*>("scoreCell"))
            if(!cell->isHidden() && cell->text()==title)return true;
          Sleep(10);
        }
        return false;
      };
      groups->setCurrentIndex(2);
      ships->setCurrentIndex(2);
      Require(waitBoard("Board 22"),"Arcade SP Type B board");
      modes->setCurrentIndex(1);
      Require(groups->isHidden() && waitBoard("Board 42"),"Deathtiny Type B board");
      QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
      Require(panel.findChild<QLabel*>("scoreStage")->text()=="ALL","Deathtiny single loop");
    }
    if(std::string_view(id)=="futari") {
      panel.findChild<QTabBar*>("boardModes")->setCurrentIndex(1);
      QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
      for(int i=0;i<300 && !panel.findChild<QLabel*>("scoreShip");++i) {
        QApplication::processEvents();
        Sleep(10);
      }
      auto* pair=panel.findChild<QLabel*>("scoreShip");
      Require(pair && pair->text()=="Reco / Palm","Arrange uses both characters");
    }
  }
  CheckSdojReplayActions(fixture.root);
  Frame frame(fixture.root,"futari");
  auto& app=frame.app;
  // An unrelated session must not displace the selected game's data check.
  Write(fixture.root/"logs/guwange/run-other/game.log","other");
  {
    int sent=0;
    bool completed=false;
    QTimer feedback;
    QObject::connect(&feedback,&QTimer::timeout,[&]{
      auto* page=app.renderer.pageView;
      if(!page || !page->isEnabled())return;
      auto* logs=page->findChild<QComboBox*>("feedbackLogs");
      auto* note=page->findChild<QPlainTextEdit*>("feedbackText");
      auto* submit=page->findChild<QPushButton*>("submit");
      if(!logs || !note || !submit || !note->toPlainText().isEmpty() ||
         (!sent && !logs->currentText().startsWith("futari"))) {page->reject();return;}
      if(sent==2){completed=true;page->reject();return;}
      if(sent)logs->setCurrentIndex(0);
      note->setPlainText(sent?"omit":"check");
      ++sent;
      submit->click();
    });
    feedback.start(60);
    app.OpenSettings("Missing game data");
    Require(completed,"No-session feedback or removal failed");
  }
  for(size_t i=0;i<LauncherCatalogue().size();++i)if(LauncherCatalogue()[i].id=="demo-test") {
    bool guide=false;
    QTimer::singleShot(80,[&]{
      auto* page=app.renderer.pageView;
      if(!page)return;
      auto* manual=page->findChild<QLabel*>("manual");
      guide=manual && manual->text()=="Demo guide" && manual->textFormat()==Qt::PlainText &&
            page->findChild<QTabBar*>("openRankings");
      page->reject();
    });
    app.renderer.GamePage(nullptr,reinterpret_cast<quintptr>(app.hwnd),i,app.rows[i],false,false,fixture.root);
    Require(guide,"Custom guide or ranking missing");
  }
  if(auto file=qEnvironmentVariable("EVAC_DROP_FIXTURE");!file.isEmpty()) {
    auto path=file.toStdWString();
    auto drop=GlobalAlloc(GHND,sizeof(DROPFILES)+(path.size()+2)*sizeof(wchar_t));
    auto* files=static_cast<DROPFILES*>(GlobalLock(drop));
    files->pFiles=sizeof(DROPFILES);files->fWide=TRUE;
    std::copy(path.begin(),path.end(),reinterpret_cast<wchar_t*>(files+1));
    GlobalUnlock(drop);
    QTimer::singleShot(100,[]{
      if(auto* notice=QApplication::activeModalWidget()) {
        if(auto* ok=notice->findChild<QPushButton*>("primary"))ok->click();
        else notice->close();
      }
    });
    SendMessageW(app.hwnd,WM_DROPFILES,reinterpret_cast<WPARAM>(drop),0);
    for(int i=0;i<300 && app.renderer.providers.install;++i){Sleep(10);app.UpdateTick();}
    Require(Ini::ReadText(fixture.root/"external/test-app/test.exe")=="offline-program" &&
            app.renderer.providers.states["demo.provider"].version=="v2.0.0","Release drag/drop install failed");
  }
  const auto folderPath=QString::fromStdWString(fixture.root.native());
  for(auto mode:{FilePicker::File,FilePicker::Folder,FilePicker::Multiple}) {
    FilePicker picker(nullptr,Language::Chinese,app.renderer.SettingsStyle(),QStringLiteral("选择文件"),mode,folderPath,
                      mode==FilePicker::Folder?QStringList{}:QStringList{"*.ini"});
    picker.show();
    QApplication::processEvents();
    auto* path=picker.findChild<QLineEdit*>("pickerPath");
    auto* ok=picker.findChild<QPushButton*>("primary");
    Require(path && ok && picker.findChild<QListView*>("pickerList"),"File picker controls");
    if(mode==FilePicker::File) {
      path->setText(folderPath+"/external/test-app/test.exe");
      path->setModified(true);
      ok->click();
      Require(picker.selectedFiles().isEmpty(),"File filter bypass");
      if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty())
        picker.grab().save(folder+"/file-picker.png");
    }
    path->setText(folderPath+(mode==FilePicker::Folder?"/user-data":"/user-data/config.ini"));
    path->setModified(true);
    ok->setFocus();
    ok->click();
    Require(picker.result()==QDialog::Accepted && picker.selectedFiles().size()==1,"File selection");
  }
  bool opened=false,download=false,done=false;
  int switched=0;
  QTimer tick;
  int elapsed=0;
  QObject::connect(&tick,&QTimer::timeout,[&]{
    auto* view=app.renderer.pageView;
    if(!view)return;
    if(++elapsed>150){view->reject();return;}
    if(!opened) {
      auto* toggle=view->findChild<QTabBar*>("openRankings");
      if(!toggle){view->reject();return;}
      view->findChild<QTabBar*>("guideEditions")->setCurrentIndex(1);
      view->findChild<QTabBar*>("guideModes")->setCurrentIndex(1);
      toggle->setCurrentIndex(1);
      opened=true;
      return;
    }
    auto* b=view->findChild<QPushButton*>("downloadReplay");
    if(!b)return;
    auto* versions=view->findChild<QTabBar*>("boardModes");
    auto* modes=view->findChild<QTabBar*>("boardDifficulty");
    auto* ships=view->findChild<QTabBar*>("boardShips");
    if(!versions || versions->count()!=3 || !modes || !ships || modes->count()!=3){view->reject();return;}
    if(!download && b->isEnabled()) {
      if(!switched && ships->count()==5){
        const auto names=view->findChildren<QLabel*>("scoreShip");
        if(names.size()!=4 || names[0]->text()!="Reco Normal" || names[1]->text()!="Palm Normal" ||
           names[2]->text()!="Reco Abnormal" || names[3]->text()!=QStringLiteral("—")){
          view->reject();return;
        }
        if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty()) {
          auto* area=view->findChild<QScrollArea*>();
          area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
          view->grab().save(folder+"/rankings-all.png");
        }
        ++switched;
        modes->setCurrentIndex(2);
        modes->setCurrentIndex(1);
        return;
      }
      if(switched==1 && ships->count()==2){++switched;ships->setCurrentIndex(1);return;}
      download=true;b->click();return;
    }
    if(!download || b->text()!=QStringLiteral("已下载"))return;
    const auto path=fixture.root/"user-data/replays/futari"/("futari-xstorage-v1-"+std::string(32,'a')+".replay");
    done=fs::exists(path) && Ini::ReadText(path)=="test-replay";
    if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty()) {
      auto* area=view->findChild<QScrollArea*>();
      area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
      view->grab().save(folder+"/rankings-zh.png");
    }
    auto* local=view->findChild<QPushButton*>("localReplays");
    if(local)local->click();
    auto* record=view->findChild<QLabel*>("localReplay");
    auto* verify=view->findChild<QPushButton*>("verifyReplay");
    if(verify)verify->click();
    done=done && record && record->text().contains("482953119") && verify && verify->text()==QStringLiteral("完整");
    Write(path,"bad-replay!");
    if(verify)verify->click();
    done=done && verify && verify->text()==QStringLiteral("异常");
    view->reject();
  });
  tick.start(80);
  app.OpenGamePage(app.selected);
  tick.stop();
  Require(done && switched==2,"Ranking view or replay download failed");
  bool restored=false;
  QTimer::singleShot(90,[&]{
    auto* view=app.renderer.pageView;
    auto* local=view->findChild<QPushButton*>("localReplays");
    restored=local && local->isVisible() && local->isChecked() &&
        view->findChild<QTabBar*>("guideEditions")->currentIndex()==1 &&
        view->findChild<QTabBar*>("guideModes")->currentIndex()==1;
    local->click();
    view->reject();
  });
  app.OpenGamePage(app.selected);
  Require(restored,"Reopening details lost the replay or guide selection");
  // Start with a restorable owner rectangle even on small CI desktops.
  // Opening the pane computes its dock edge and overlap from this rectangle.
  const RECT ownerBounds=FitToWorkArea({24,36,1074,861});
  Require(SetWindowPos(app.hwnd,nullptr,ownerBounds.left,ownerBounds.top,
                       ownerBounds.right-ownerBounds.left,ownerBounds.bottom-ownerBounds.top,
                       SWP_NOACTIVATE|SWP_NOZORDER),"Could not size library for docking");
  QApplication::processEvents();
  auto sideIcon=app.layout.side_button();
  frame.Click(sideIcon);
  QApplication::processEvents();
  auto* side=app.renderer.sideView.data();
  Require(side && side->isVisible() && side->isWindow() && !side->isModal() && !app.renderer.pageView,
          "Independent details must leave the library interactive");
  auto* sections=side->findChild<QTabBar*>("openRankings");
  Require(sections && sections->currentIndex()==1,"Independent details lost the selected section");
  sections->setCurrentIndex(0);
  side->findChild<QTabBar*>("guideEditions")->setCurrentIndex(0);
  side->findChild<QTabBar*>("guideEditions")->setCurrentIndex(1);
  sections->setCurrentIndex(1);
  // Exercise the actual Win32 pump, without a nested Qt exec().
  const auto deadline=GetTickCount64()+4000;
  while(GetTickCount64()<deadline && !side->findChild<QLabel*>("scoreShip")) {
    MSG message{};
    while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    Sleep(10);
  }
  Require(side->findChild<QLabel*>("scoreShip"),"Detached leaderboard stopped outside Qt exec");
  QApplication::processEvents();
  RECT mainRect{},sideRect{};
  GetWindowRect(app.hwnd,&mainRect);
  GetWindowRect(reinterpret_cast<HWND>(side->winId()),&sideRect);
  if(GetSystemMetrics(SM_CXSCREEN)>2200 && GetSystemMetrics(SM_CYSCREEN)>950)
  {
    Require(sideRect.left==mainRect.right && sideRect.top==mainRect.top && sideRect.bottom==mainRect.bottom,
            "Detached details must match the exact library edges");
    auto checkMove=[&](int x,int y) {
      SetWindowPos(app.hwnd,nullptr,x,y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
      QApplication::processEvents();
      RECT after{},anchor{};
      GetWindowRect(app.hwnd,&anchor);
      GetWindowRect(reinterpret_cast<HWND>(side->winId()),&after);
      Require(after.left==anchor.right && after.top==anchor.top && after.bottom==anchor.bottom &&
              after.right-after.left==sideRect.right-sideRect.left,"Moving a docked pair resized or flipped details");
    };
    checkMove(GetSystemMetrics(SM_CXSCREEN)-1250,-20);
    checkMove(mainRect.left,mainRect.top);
  }
  if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty())
    side->grab().save(folder+"/independent.png");
  QWidget* header=side->findChild<QFrame*>("navigation");
  Require(header && !header->findChild<QLabel*>(),"Detached header should only show the close button");
  auto* closeButton=header->findChild<QPushButton*>("back");
  Require(closeButton && closeButton->isVisible(),"Detached close button missing");
  const auto center=closeButton->rect().center();
  QEnterEvent enterClose(center,closeButton->mapTo(side,center),closeButton->mapToGlobal(center));
  QApplication::sendEvent(closeButton,&enterClose);
  const auto red=QColor(210,48,55);
  Require(closeButton->grab().toImage().pixelColor(5,5)==red,"Close hover missing");
  QEvent leaveClose(QEvent::Leave);
  QApplication::sendEvent(closeButton,&leaveClose);
  Require(closeButton->grab().toImage().pixelColor(5,5)!=red,"Close hover persisted after leave");
  auto drag=[&](QPoint offset){
    const QPointF start=header->mapToGlobal(QPoint(45,18));
    auto send=[&](QEvent::Type type,QPointF global){
      QMouseEvent mouse(type,header->mapFromGlobal(global),global,
                        type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
      QApplication::sendEvent(header,&mouse);
    };
    send(QEvent::MouseButtonPress,start);
    send(QEvent::MouseMove,start+offset);
    send(QEvent::MouseButtonRelease,start+offset);
  };
  if(GetSystemMetrics(SM_CXSCREEN)>2200 && GetSystemMetrics(SM_CYSCREEN)>950) {
    auto origin=side->pos();
    drag(QPoint(65,45));
    Require(side->pos()!=origin,"Title bar did not detach details");
    drag(origin-side->pos()+QPoint(5,8));
    QApplication::processEvents();
    RECT snapped{};
    GetWindowRect(reinterpret_cast<HWND>(side->winId()),&snapped);
    if(snapped.left!=sideRect.left || snapped.top!=sideRect.top)
      fprintf(stderr,"Side before %ld,%ld after %ld,%ld origin %d,%d current %d,%d\n",sideRect.left,sideRect.top,
              snapped.left,snapped.top,origin.x(),origin.y(),side->x(),side->y());
    Require(snapped.left==sideRect.left && snapped.top==sideRect.top,"Dragging to an edge did not reattach details");
  }
  auto* grip=side->findChild<QWidget*>(QStringLiteral("edge%1").arg(int(Qt::RightEdge)));
  Require(grip && grip->isVisible(),"Pane must have a right resize edge");
  header=grip;
  const int oldWidth=side->width();
  drag(QPoint(55,0));
  QApplication::processEvents();
  Require(side->width()>=oldWidth+52,"Dragging the right edge did not resize details");
  const auto resized=side->geometry();
  const auto initialGame=app.selected;
  const auto otherGame=initialGame==app.library.visible.front()?app.library.visible.at(1):app.library.visible.front();
  app.Select(otherGame);
  QApplication::processEvents();
  Require(app.renderer.sideView && app.renderer.sideView->property("gameIndex").toInt()==int(otherGame),
          "Detached pane did not follow selection");
  app.SelectLanguage(1);
  QApplication::processEvents();
  Require(app.renderer.sideView && app.renderer.sideView->windowTitle().contains("Game details"),
          "Detached pane did not follow language");
  app.SelectLanguage(0);
  app.Select(initialGame);
  QApplication::processEvents();
  Require(app.renderer.sideView && app.renderer.sideView->geometry()==resized,"Selection changed pane geometry");
  app.SaveLayout();
  app.renderer.CloseSide();
  app.renderer.pane={};
  app.RestoreLayout();
  Require(app.renderer.reopenSide,"Open state not saved");
  app.ShowSide();
  QApplication::processEvents();
  Require(app.renderer.sideView && app.renderer.sideView->geometry()==resized,"Docked geometry not restored");
  frame.Click(app.layout.side_button());
  Require(!app.renderer.sideView && IsWindowEnabled(app.hwnd),"Second click must close independent details");
  app.SetBigPicture(true);
  QTimer check;
  elapsed=0;
  bool split=false;
  QObject::connect(&check,&QTimer::timeout,[&]{
    auto* view=app.renderer.pageView;
    if(!view)return;
    if(++elapsed>80){view->reject();return;}
    auto* b=view->findChild<QPushButton*>("downloadReplay");
    if(!b || !b->isEnabled())return;
    auto* left=view->findChild<QScrollArea*>("detailsScroll");
    auto* right=view->findChild<QScrollArea*>("rankingScroll");
    split=left && right && left->isVisible() && right->isVisible() && left->geometry().right()<right->x() &&
          view->findChild<QTabBar*>("boardModes")->currentIndex()==0 &&
          view->findChild<QTabBar*>("boardDifficulty")->currentIndex()==1 &&
          view->findChild<QTabBar*>("boardShips")->currentIndex()==1 &&
          !view->findChild<QTabBar*>("openRankings");
    if(auto folder=qEnvironmentVariable("EVAC_DETAIL_PREVIEW");!folder.isEmpty())
      view->grab().save(folder+"/big-rankings.png");
    if(split) {
      auto* summary=view->findChild<QWidget*>("gameSummary");
      split=summary && summary->height()<200;
      right->setMaximumHeight(200);
      QApplication::processEvents();
      view->findChild<QTabBar*>("boardShips")->setFocus();
      const auto leftY=left->verticalScrollBar()->value();
      app.renderer.PageInput(MenuKey::Down);
      split=split && right->verticalScrollBar()->value()>0 && left->verticalScrollBar()->value()==leftY;
    }
    view->reject();
  });
  check.start(80);
  app.OpenGamePage(app.selected);
  check.stop();
  app.SetBigPicture(false);
  Require(split,"Split detail columns or saved ranking filters missing");
  bool settings=false;
  QTimer::singleShot(100,[&]{
    if(auto* page=app.renderer.pageView) {
      settings=page->findChild<QComboBox*>("launchResolution")!=nullptr;
      for (const auto* id:{"espgaluda2","futari","sdoj","espgaluda","ibara","daioujou-ps2"}) {
        auto* menu=page->findChild<QComboBox*>(QString::fromLatin1(id)+"MenuLanguage");
        settings=settings && menu && menu->count()==2 && menu->currentIndex()==0;
      }
      settings=settings && !page->findChild<QComboBox*>("rtype-finalMenuLanguage");
      page->reject();
    }
  });
  app.OpenSettings();
  Require(settings,"External catalogue prevented opening settings");
}

int wmain(int count,wchar_t** arguments) {

  try {
    const bool guideCopy=count==2 && std::wstring_view(arguments[1])==L"--guide-copy";
    if(guideCopy) {
      // Separate clipboard and desktop. Never exercise Copy on the user's station.
      auto station=CreateWindowStationW(nullptr,0,GENERIC_ALL,nullptr);
      Require(station && SetProcessWindowStation(station),"Create isolated clipboard");
      auto desktop=CreateDesktopW(L"GuideTest",nullptr,nullptr,0,GENERIC_ALL,nullptr);
      Require(desktop && SetThreadDesktop(desktop),"Create isolated desktop");
    }
    Check(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"Initialize test COM");
    struct Apartment {~Apartment(){CoUninitialize();}} apartment;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    LauncherQtArgs args;
    QApplication qt(args.argc,args.argv);
    launcherPrompt=[](const LibraryRenderer&,const TASKDIALOGCONFIG& config,int& result){
      return FixtureNicknameDialog(&config,&result,nullptr,nullptr);
    };
    WNDCLASSW definition{};definition.lpfnWndProc=App::Window;definition.hInstance=GetModuleHandleW(nullptr);definition.lpszClassName=kWindowClass;
    Require(RegisterClassW(&definition)!=0,"Register production window handler");
    if(count==3 && std::wstring_view(arguments[1])==L"--community-checks")CommunityChecks(Utf8(arguments[2]));
    else if(guideCopy)GuideCopyCheck();
    else if(count==8 && std::wstring_view(arguments[1])==L"--readback")ColdReadback(arguments[2],arguments[3],arguments[4],arguments[5],_wtoi(arguments[6]),_wtoi(arguments[7]));
    else if(count==5 && std::wstring_view(arguments[1])==L"--instance-host")InstanceHost(arguments[2],arguments[3],arguments[4]);
    else if(count==4 && std::wstring_view(arguments[1])==L"--instance-probe")InstanceProbe(arguments[2],arguments[3]);
    else if(count==3 && std::wstring_view(arguments[1])==L"--visual-checks")VisualChecks(arguments[2]);
    else if(count==3 && std::wstring_view(arguments[1])==L"--drag-previews")DragVisualChecks(arguments[2]);
    else if(count==3 && std::wstring_view(arguments[1])==L"--cover-sizing-previews")VisualChecks(arguments[2],true);
    else if(count==2 && std::wstring_view(arguments[1])==L"--window-size-checks")WindowSizeChecks();
    else if(count==2 && std::wstring_view(arguments[1])==L"--big-picture-sdl-checks")MenuControllerChecks();
    else if(count==2 && std::wstring_view(arguments[1])==L"--lingering-game")LingeringGameHost();
    else if(count==2 && std::wstring_view(arguments[1])==L"--direct-game")return DirectGameHost();
    else if(count==2 && std::wstring_view(arguments[1])==L"--game-page-checks")GamePageChecks();
    else if(count==1)MainChecks();
    else throw std::runtime_error("Unexpected launcher test arguments");
    std::cout<<checks<<" launcher integration checks passed.\n";
    return 0;
  }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
