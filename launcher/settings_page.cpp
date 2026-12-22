#include "chevron.h"
#include "launcher/data_report.h"
#include "launcher/data_settings.h"
#include "launcher/library_scan.h"
#include "launcher/library_view.h"
#include "launcher/input_settings.h"
#include "launcher/preferences.h"
#include "launcher/sdoj_recomp.h"
#include "common/controller_bindings.h"
#ifdef _WIN32
#include "launcher/log_upload.h"
#else
#include "launcher/reports_linux.h"
#endif
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QDialog>
#include <QEventLoop>
#include "dialogs.h"
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>
#include "online_catalogue.h"
#include "player_backup.h"
#include <QDesktopServices>
#include <QUrl>
#include <QWindow>
#include <future>
#include <chrono>

namespace cave::launcher {
namespace {
QString Sheet(const DesktopPalette& c) {
  auto hex=[](QRgb rgb){return QColor::fromRgb(rgb).name();};
  return QStringLiteral(R"(
    QWidget { background:transparent; color:%1; font-size:14px; }
    QDialog#preferences, QWidget#side { background:%2; }
    QWidget#content, QMenu, QComboBox QAbstractItemView, QListView#pickerList { background:%3; }
    QWidget#content { border:1px solid %4; }
    QWidget#divider {background:%4;}
    QLabel#title {font-size:22px;font-weight:700;}
    QLabel#hint {color:%5;font-size:13px;}
    QLabel#group {font-size:16px;font-weight:600;}
    QPushButton,QComboBox,QLineEdit,QPlainTextEdit,QTableWidget {
      background:%3;border:1px solid %4;padding:7px 10px;
      selection-background-color:%6;selection-color:%7;
    }
    QComboBox {padding-right:24px;min-height:20px;}
    QComboBox::drop-down {border:0;width:24px;}
    QComboBox::down-arrow {image:none;width:0;height:0;}
    QComboBox QAbstractItemView {border:1px solid %4; padding:4px;outline:0;}
    QComboBox QAbstractItemView::item {min-height:28px;padding:3px 8px;}
    QTableWidget {padding:0;outline:0;alternate-background-color:%2;}
    QHeaderView::section {background:%2;color:%5;border:0;padding:7px;}
    QPushButton#nav {text-align:left;border:none;background:transparent;padding:11px 13px;}
    QPushButton:hover,QPushButton#nav:hover,QMenu::item:selected {background:%8;}
    QPushButton#nav:checked,QPushButton#primary,QPushButton#submit,QRadioButton:checked {background:%6;color:%7;border-color:%6;}
    QPushButton#submit:disabled,QPushButton:disabled,QComboBox:disabled {background:%2;color:%5;}
    QRadioButton {padding:7px 9px;border:1px solid %4;}
    QRadioButton::indicator {width:0;height:0;}
    QPlainTextEdit:focus,QComboBox:focus,QPushButton:focus,QTableWidget:focus {border:1px solid %9;}
    QScrollArea {border:0;}
    QScrollBar:vertical {background:transparent;width:10px;margin:0;}
    QScrollBar::handle:vertical {background:%5;min-height:28px;}
    QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;}
    QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:transparent;}
    QListView#pickerList {padding:5px;border:1px solid %4;outline:none;}
    QListView#pickerList::item {padding:6px;}
    QListView#pickerList::item:hover {background:%8;}
    QListView#pickerList::item:selected {background:%6;color:%7;}
    QLineEdit:focus {border:1px solid %9;}
    QProgressBar {background:%3;border:1px solid %4;text-align:center;}
    QProgressBar::chunk {background:%6;}
    QMenu {padding:6px;border:1px solid %4;}
    QMenu::item {padding:9px 28px 9px 14px;}
  )").arg(hex(c.text),hex(c.background),hex(c.card),hex(c.border),hex(c.muted_text),
          hex(c.action),hex(c.action_text),hex(c.hover),hex(c.selection));
}
// Draw the disclosure mark at the current device scale, including on the
// existing binding editor's combos. Keep mouse events on the control.
struct Panel final:QDialog {
  bool sending{};
  explicit Panel(QWidget* parent):QDialog(parent,parent?Qt::Widget:Qt::FramelessWindowHint) {
    setWindowFlags(parent?Qt::Widget:Qt::FramelessWindowHint);
    setObjectName("preferences");
    setAttribute(Qt::WA_StyledBackground);
    setAttribute(Qt::WA_QuitOnClose,false);
  }
  void reject() override {if(!sending)QDialog::reject();}
};
QString PathText(const fs::path& path){return QString::fromStdString(Utf8(path));}
#ifdef _WIN32
using Run=reports::Session;
fs::path LogPath(const Run& r){return r.directory;}
#else
using Run=reports::LogSession;
fs::path LogPath(const Run& r){return r.path;}
#endif
struct Delivery {
  QStringList receipts;
  QString error;
  bool sentLog{};
};
Delivery Deliver(const fs::path& root,size_t index,const std::optional<Run>& log,bool dataCheck,
                 const fs::path& file,const std::string& message) {
  Delivery out;
  try {
    const std::string id=log?log->game:std::string(LauncherCatalogue()[index].id);
    if(log) {
#ifdef _WIN32
      const auto archive=reports::Package(root,*log,message);
      const auto endpoint=ResolveSharedSettings(Ini::Load(ConfigPath(root))).endpoint;
      out.receipts<<QString::fromStdString(reports::Upload(endpoint,archive));
#else
      out.receipts<<QString::fromStdString(reports::SendLog(root,*log,message));
#endif
      out.sentLog=true;
    } else if(dataCheck || file.empty()) {
      // Scan on the upload worker only if the player kept the data check selected.
      const auto content=dataCheck?reports::DataReport(LibraryScan(root).Read(index).inspection):message;
      QTemporaryDir temp;
      QFile text(temp.filePath(dataCheck?"runtime-check.txt":"feedback.txt"));
      if(!temp.isValid() || !text.open(QIODevice::WriteOnly) ||
         text.write(content.data(),qint64(content.size()))!=qint64(content.size()) || !text.flush())
        throw std::runtime_error("Cannot prepare feedback");
      text.close();
      out.receipts<<QString::fromStdString(reports::SendFeedback(root,id,fs::u8path(text.fileName().toStdString()),message));
      out.sentLog=dataCheck;
    }
    if(!file.empty()) {
      auto progress=[](uint64_t,uint64_t){};
#ifdef _WIN32
      out.receipts<<QString::fromStdString(reports::UploadFile(root,id,file,message,progress));
#else
      reports::LinuxFileUpload transfer(root,id,file,message);
      out.receipts<<QString::fromStdString(transfer.Send(std::atomic_bool{false},progress));
#endif
    }
  } catch(const std::exception& error) {out.error=QString::fromUtf8(error.what());}
  return out;
}
}

QString LibraryRenderer::SettingsStyle() const {return Sheet(Colors());}

int LibraryRenderer::LanguageMenu(QPoint bottomRight) const {
  struct LanguageList final:QMenu {
    QAction* current{};
    QColor dot;
    void paintEvent(QPaintEvent* e) override {
      QMenu::paintEvent(e);
      if(!current)return;
      const auto r=actionGeometry(current);
      QPainter p(this);
      p.setRenderHint(QPainter::Antialiasing);
      p.setPen(Qt::NoPen);
      p.setBrush(dot);
      p.drawEllipse(QPointF(r.right()-13,r.center().y()),2.5,2.5);
    }
  } menu;
  menu.dot=QColor::fromRgb(Colors().accent);
  menu.setWindowFlag(Qt::NoDropShadowWindowHint);
  menu.setFont(LauncherFont(language));
  menu.setStyleSheet(Sheet(Colors()));
  const auto& codes=kLanguageChoices;
  int i=0;
  for(auto label:{"简体中文","English","日本語","한국어"}) {
    auto* item=menu.addAction(QString::fromUtf8(label));
    if(language==codes[i])menu.current=item;
    item->setData(i++);
  }
  auto* chosen=menu.exec(bottomRight-QPoint(menu.sizeHint().width(),-5));
  return chosen?chosen->data().toInt():-1;
}

std::optional<size_t> LibraryRenderer::DropPackage(QWidget* parent,const fs::path& root,const fs::path& package) {
  if(providers.install)return {};
  auto match=InspectPackage(package);
  const auto& p=*match.provider;
  const auto text=DialogText(language,"本地安装","Local install","ローカルインストール","로컬 설치");
  Notice confirm(parent,SettingsStyle(),text,QString::fromStdString(p.repository)+"\n"+PathText(package.filename())+
     "\nSHA-256   "+QString::fromStdString(match.release.program->sha256)+"\n\n"+
     DialogText(language,"请确认版本号。仅安装来自可信来源的程序，离线包无法验证发布者。已有程序将保留一份回退备份。",
       "Confirm the version. Install only trusted files. The publisher cannot be verified offline. The previous program will be backed up.",
       "バージョンを確認してください。発行元を検証できないため信頼できるファイルのみ使用してください。以前の版は保存されます。","버전을 확인하세요. 신뢰할 수 있는 파일만 설치하세요. 오프라인에서는 배포자를 검증할 수 없습니다. 이전 프로그램은 백업됩니다."));
  auto* version=new QLineEdit(QString::fromStdString(match.release.tag));
  version->setPlaceholderText("v1.2.3");
  static_cast<QVBoxLayout*>(confirm.layout())->insertWidget(2,version);
  confirm.add(DialogText(language,"安装","Install","インストール","설치"),true);
  confirm.add(DialogText(language,"取消","Cancel","キャンセル","취소"));
  if(confirm.exec()!=QDialog::Accepted)return {};
  match.release.tag=version->text().trimmed().toStdString();
  for(size_t i=0;i<LauncherCatalogue().size();++i)if(LauncherCatalogue()[i].id==p.edition) {
    providers.InstallLocal(root,p,std::move(match.release),package);
    RefreshVersions();
    return i;
  }
  return {};
}

LibraryRenderer::SettingsResult LibraryRenderer::SettingsPage(QWidget* parent,quintptr nativeOwner,
    const fs::path& root,size_t index,bool external,std::function<void(QWidget*)> dataMenu,QString failure,
    std::function<void(const fs::path&)> openFile) {
  if(pageView)return SettingsResult::Back;
  const auto& game=LauncherCatalogue()[index];
  const auto before=Ini::ReadText(EnsureConfig(root));
  const auto ini=Ini::Parse(before);
  const auto shared=ResolveSharedSettings(Ini::Parse(WithPackageDisplayDefaults(root,before)));
  auto tr=[lang=language](const char* zh,const char* en,const char* ja,const char* ko) {
    return DialogText(lang,zh,en,ja,ko);
  };
#ifdef _WIN32
  auto owner=reinterpret_cast<HWND>(nativeOwner);
  std::unique_ptr<QWindow> host(QWindow::fromWinId(WId(nativeOwner)));
  if(!host)return SettingsResult::Back;
#else
  (void)nativeOwner;
#endif
  Panel page(parent);
  QScopedValueRollback<QDialog*> active(pageView,&page);
  page.setFont(LauncherFont(language));
  page.setStyleSheet(Sheet(Colors()));
  auto* row=new QHBoxLayout(&page);
  row->setContentsMargins(20,20,20,20);
  row->setSpacing(20);
  auto* side=new QVBoxLayout;
  row->addLayout(side);
  auto* card=new QWidget;
  card->setObjectName("content");
  card->setAttribute(Qt::WA_StyledBackground);
  row->addWidget(card,1);
  auto* body=new QVBoxLayout(card);
  body->setContentsMargins(22,18,22,18);
  body->setSpacing(14);
  auto label=[](QString title,const char* name="hint"){
    auto* w=new QLabel(title);
    w->setObjectName(name);
    w->setTextFormat(Qt::PlainText);
    w->setWordWrap(true);
    return w;
  };
  auto button=[](QString text,const char* name=""){
    auto* b=new QPushButton(text);
    b->setAutoDefault(false);
    b->setObjectName(name);
    return b;
  };
  auto* back=button(tr("←  返回游戏库","←  Library","←  ライブラリ","←  라이브러리"));
  side->addWidget(back);
  side->addSpacing(22);
  auto* title=label({},"title");
  body->addWidget(title);
  auto* context=label(SettingsGameName(game,language));
  body->addWidget(context);
  auto* stack=new QStackedWidget;
  body->addWidget(stack,1);
  auto* status=label({});
  status->hide();
  body->addWidget(status);
  auto* apply=button(tr("保存设置","Save settings","設定を保存","설정 저장"),"primary");
  auto* footer=new QHBoxLayout;
  footer->addStretch();footer->addWidget(apply);
  body->addLayout(footer);
  auto* group=new QButtonGroup(&page);
  const std::array headings{tr("画面","Display","画面","화면"),tr("输入设置","Input","入力設定","입력 설정"),
      tr("游戏设置","Game settings","ゲーム設定","게임 설정"),tr("游戏数据","Game data","ゲームデータ","게임 데이터"),tr("反馈 / 提交 Bug","Feedback / Bug","ご意見・不具合","의견 / 버그"),
      tr("社区与项目","Community","コミュニティ","커뮤니티"),tr("备份与恢复","Backups","バックアップ","백업")};
  for(int n=0;n<int(headings.size());++n) {
    auto* item=button(headings[n],"nav");
    item->setMinimumWidth(150);
    item->setCheckable(true);
    group->addButton(item,n);
    side->addWidget(item);
  }
  side->addStretch();
  auto addTab=[&](){
    auto* scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    auto* inner=new QWidget;
    scroll->setWidget(inner);
    stack->addWidget(scroll);
    auto* panel=new QVBoxLayout(inner);
    panel->setContentsMargins(1,3,12,3);
    panel->setSpacing(12);
    return panel;
  };
  auto* video=addTab();
  std::vector<std::function<void(std::vector<IniEdit>&)>> collect;
  auto combo=[&](QVBoxLayout* layout,QString name,QStringList options,int initial) {
    auto* line=new QHBoxLayout;
    line->addWidget(label(name,"field"),1);
    auto* choice=new QComboBox;
    choice->setFixedWidth(218);
    choice->addItems(options);
    choice->setCurrentIndex(initial);
    line->addWidget(choice);
    layout->addLayout(line);
    return choice;
  };
  auto bind=[&](QComboBox* choice,std::string section,std::string key,std::vector<std::string> values) {
    const int original=choice->currentIndex();
    collect.emplace_back([=](auto& changes){
      const int n=choice->currentIndex();
      if(n!=original && n>=0)changes.push_back({section,key,values.at(n),values.at(n).empty()});
    });
  };
  auto toggle=[&](QVBoxLayout* panel,QString name,std::string section,std::string key,bool on) {
    auto* choice=combo(panel,name,{tr("关闭","Off","オフ","닫기"),tr("开启","On","オン","켬")},on);
    bind(choice,section,key,{"false","true"});
  };
  video->addWidget(label(tr("启动分辨率","Launch resolution","起動時の解像度","시작 해상도"),"group"));
  const bool arcade=FindArcadeRecomp(game.id)!=nullptr;
  auto modes=GameDisplayChoices({shared.fullscreen,shared.window_width,shared.window_height},arcade);
  QStringList resolutions{tr("无边框全屏","Borderless fullscreen","ボーダーレス全画面","테두리 없는 전체 화면")};
  int selectedMode=0;
  for(size_t i=1;i<modes.size();++i) {
    const auto [full,w,h]=modes[i];
    const auto ratio=w*9==h*16?"16:9":w*10==h*16?"16:10":"";
    resolutions<<(arcade?tr("窗口模式","Windowed","ウィンドウ","창 모드"):QString("%1 × %2   %3").arg(w).arg(h).arg(ratio));
    if(!shared.fullscreen && shared.window_width==w && shared.window_height==h)selectedMode=int(i);
  }
  auto* resolution=combo(video,tr("游戏窗口","Game window","ゲームウィンドウ","게임 창"),resolutions,selectedMode);
  resolution->setObjectName("launchResolution");
  collect.emplace_back([=](auto& changes){
    if(resolution->currentIndex()==selectedMode)return;
    auto d=modes.at(resolution->currentIndex());
    changes.push_back({"display","fullscreen",d.fullscreen?"true":"false"});
    if(!d.fullscreen && !arcade) {
      changes.push_back({"display","window_width",std::to_string(d.width)});
      changes.push_back({"display","window_height",std::to_string(d.height)});
    }
  });
  video->addWidget(label(tr("窗口尺寸以像素计。街机移植版和独立项目可能由游戏自行管理窗口。",
      "Window sizes are in pixels. Some arcade ports and external projects manage their own windows.",
      "サイズはピクセル単位です。一部の移植版や外部プロジェクトは独自にウィンドウを管理します。","창 크기는 픽셀 단위입니다. 일부 아케이드 이식판과 외부 프로젝트는 창을 직접 관리합니다.")));
  video->addSpacing(10);
  video->addWidget(label(tr("画面同步与延迟","Sync and latency","同期と遅延","동기화와 지연"),"group"));
  toggle(video,tr("垂直同步","Vertical sync","垂直同期","수직 동기화"),"display","vsync",shared.vsync);
  bind(combo(video,"NVIDIA Reflex",{tr("关闭","Off","オフ","닫기"),tr("自动","Auto","自動","자동")},shared.xbox360_reflex),
       "display","reflex",{"off","auto"});
  toggle(video,"AMD Radeon Anti-Lag 2","display","amd_anti_lag",shared.amd_anti_lag);
  auto divider=[](QVBoxLayout* layout){
    auto* rule=new QWidget;
    rule->setObjectName("divider");
    rule->setAttribute(Qt::WA_StyledBackground);
    rule->setFixedHeight(1);
    layout->addWidget(rule);
  };
  video->addSpacing(10);
  video->addWidget(label(tr("各游戏画面设置","Per-game display","ゲーム別の画面設定","게임별 화면 설정"),"group"));
  video->addWidget(label(tr("PS4 游戏可开启 NEO 模式，使用 PS4 Pro 的 1080p 合成输出。",
    "NEO mode enables PS4 Pro 1080p compositing for PS4 games.",
    "PS4 ゲームで NEO モードを有効にすると PS4 Pro の 1080p 合成出力を使用します。","NEO 모드를 켜면 PS4 게임에서 PS4 Pro의 1080p 합성 출력을 사용합니다.")));
  auto* input=controls::InputPanel(stack,root,game,language,!external && !FindArcadeRecomp(game.id));
  input->setObjectName("inputPanel");
  stack->addWidget(input);
  auto* games=addTab();
  const auto inherit=tr("跟随全局","Use global","共通設定","공통");
#ifdef _WIN32
  games->addWidget(label("PS4 · EVAC","group"));
  toggle(games,tr("加快启动时的资源加载（实验）","Faster startup loading (experimental)",
                  "起動時の読み込み高速化（試験機能）","시작 로딩 가속 (실험 기능)"),"ps4","fast_startup",shared.ps4_fast_startup);
#endif
  games->addWidget(label("Xbox 360 · EVAC","group"));
  toggle(games,tr("加快片头播放（实验）","Faster startup logos (experimental)",
                  "起動ロゴの早送り（試験機能）","시작 로고 빨리 넘기기 (실험 기능)"),"xbox360_intro","enabled",shared.xbox360_fast_intro);
  toggle(games,tr("加快存档和录像读取（实验）","Faster save and replay loading (experimental)",
                  "セーブ・リプレイの読み込み高速化（試験機能）","세이브·리플레이 로딩 가속 (실험 기능)"),"xbox360","fast_save_reads",shared.fast_save_reads);
  for(const auto& entry:LauncherCatalogue()) {
    auto id=std::string(entry.id);
    if(FindArcadeRecomp(id) || entry.backend=="external")continue;
    const auto section="game."+id;
    const auto name=SettingsGameName(entry,language);
    auto cfg=ResolveSettings(ini,id);
    const bool hasFrameDelay=id=="sdoj" || id=="espgaluda2" || id=="guwange";
    if(hasFrameDelay || SupportsEnglishMenu(id)) {
      divider(games);
      games->addWidget(label(name,"group"));
    }
    if(hasFrameDelay) {
      QStringList names;
      std::vector<std::string> values;
      const int current=id=="sdoj"?cfg.sdoj_frame_delay:id=="espgaluda2"?cfg.g2_frame_delay:cfg.guwange_post_swap_wait?0:2;
      const int last=id=="sdoj"?3:2;
      for(int i=0;i<=last;++i) {
        if(id=="guwange" && i==1)continue;
        values.push_back(std::to_string(i));
        names<<QString::number(i)+"   "+(i==0?tr("默认","Default","初期値","기본값"):i==last?tr("原始时序","Original","オリジナル","오리지널"):
             i==1?tr("低延迟","Low latency","低遅延","저지연"):tr("均衡","Balanced","バランス","균형"));
      }
      bind(combo(games,tr("帧延迟","Frame delay","フレーム遅延","프레임 지연"),names,id=="guwange" && current?1:current),section,"frame_delay",values);
    }
    if(id=="guwange") {
      bind(combo(games,tr("游戏语言","Game language","ゲーム言語","게임 언어"),{"English","日本語"},cfg.guwange_japanese?1:0),
          section,"language",{"en","ja"});
    }
    if(SupportsEnglishMenu(id)) {
      auto* languageChoice=combo(games,tr("游戏内语言","In-game language","ゲーム内言語","게임 내 언어"),
          {tr("原版","Original","オリジナル","오리지널"),tr("强制英语","Force English","英語に固定","영어로 고정")},
          cfg.english_translation?1:0);
      languageChoice->setObjectName(QString::fromStdString(id+"MenuLanguage"));
      bind(languageChoice,section,"english_translation",{"false","true"});
    }
    if(id=="sdoj") {
      toggle(games,tr("与 eandis 共享存档副本（实验）","Share a save copy with eandis (experimental)",
                      "eandis とセーブのコピーを共有（試験機能）","eandis와 세이브 사본 공유 (실험 기능)"),section,"shared_save_copy",SharedSdojSave(ini));
      games->addWidget(label(tr("首次启动时复制 EVAC 默认存档。关闭后各自使用原存档，副本中的进度不会写回。",
          "The first launch copies the EVAC default save. Turning this off restores separate saves without merging progress.",
          "初回起動時に EVAC の標準セーブをコピーします。オフにすると元のセーブに戻り、進行状況は統合されません。","첫 실행 시 EVAC 기본 세이브를 복사합니다. 끄면 진행 상황을 합치지 않고 별도 세이브로 돌아갑니다.")));
    }
#ifdef _WIN32
    if(id=="sdoj") {
      const auto backend=SdojInputBackend(ini);
      bind(combo(games,tr("eandis 手柄输入","eandis controller","eandis 入力","eandis 컨트롤러 입력"),
          {tr("自动","Automatic","自動","자동"),"XInput","SDL"},backend=="sdl"?2:backend=="xinput"?1:0),
          section,"eandis_input_backend",{"","xinput","sdl"});
    }
#endif
    divider(video);
    video->addWidget(label(name,"field"));
    auto* line=new QHBoxLayout;
    video->addLayout(line);
    auto column=[&](QString title,int stretch) {
      auto* col=new QVBoxLayout;
      col->setSpacing(4);
      col->addWidget(label(title));
      auto* box=new QComboBox;
      box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
      box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
      col->addWidget(box);
      line->addLayout(col,stretch);
      return box;
    };
    const auto ds=section+".display";
    const bool hasDisplay=ini.Get(ds,"fullscreen") || ini.Get(ds,"window_width") || ini.Get(ds,"window_height");
    auto sizes=GameDisplayChoices({cfg.fullscreen,cfg.window_width,cfg.window_height},false);
    QStringList items{inherit,resolutions.front()};
    int n=hasDisplay?1:0;
    for(size_t i=1;i<sizes.size();++i) {
      auto d=sizes[i];
      items<<QString("%1 × %2").arg(d.width).arg(d.height);
      if(hasDisplay && !cfg.fullscreen && d.width==cfg.window_width && d.height==cfg.window_height)n=int(i)+1;
    }
    auto* local=column(tr("分辨率","Resolution","解像度","해상도"),5);
    local->setObjectName(QString::fromStdString(ds+".resolution"));
    local->addItems(items);
    local->setCurrentIndex(n);
    collect.emplace_back([=](auto& edits){
      int v=local->currentIndex();
      if(v==n)return;
      if(!v) {
        for(auto k:{"fullscreen","window_width","window_height"})edits.push_back({ds,k,"",true});
      } else {
        auto d=sizes.at(v-1);
        edits.push_back({ds,"fullscreen",d.fullscreen?"true":"false"});
        if(!d.fullscreen) {
          edits.push_back({ds,"window_width",std::to_string(d.width)});
          edits.push_back({ds,"window_height",std::to_string(d.height)});
        }
      }
    });
    auto* sync=column(tr("垂直同步","VSync","垂直同期","수직 동기화"),4);
    sync->addItems({inherit,tr("关闭","Off","オフ","닫기"),tr("开启","On","オン","켬")});
    sync->setCurrentIndex(ini.Get(ds,"vsync")?1+int(cfg.vsync):0);
    bind(sync,ds,"vsync",{"","false","true"});
    if(entry.backend=="ps4") {
      auto* neo=column(tr("NEO 模式","NEO mode","NEO モード","NEO 모드"),3);
      neo->addItems({tr("关闭","Off","オフ","닫기"),tr("开启","On","オン","켬")});
      neo->setCurrentIndex(cfg.neo);
      bind(neo,section,"neo",{"false","true"});
    } else line->addStretch(3);
#ifdef __linux__
    if(id=="futari" || id=="espgaluda2") {
      const auto* follow=ini.Get(section,"cerroverb_display");
      toggle(video,tr("cerroverb 同步窗口与垂直同步设置","Apply window and VSync settings to cerroverb",
                      "ウィンドウと垂直同期を cerroverb に適用","창 및 수직 동기화 설정을 cerroverb에 적용"),section,"cerroverb_display",follow && follow->text=="true");
    }
#endif
  }
  video->addStretch();
  divider(games);
  games->addWidget(label(tr("以上为 EVAC 内置版本设置。第三方版本可能有独立配置。",
    "These settings apply to EVAC builds. External projects may use their own configuration.",
    "EVAC 内蔵版の設定です。外部版には独自の設定がある場合があります。","이 설정은 EVAC 빌드에 적용됩니다. 외부 프로젝트는 자체 설정을 사용할 수 있습니다.")));
  games->addStretch();
  auto* links=new QHBoxLayout;
  auto* config=button(tr("打开配置文件","Open config file","設定ファイルを開く","설정 파일 열기"));
  links->addWidget(config);links->addStretch();
  games->addLayout(links);
  auto* locations=addTab();
  auto* more=button(tr("更多操作…","More actions…","その他の操作…","기타 작업…"));
  more->setEnabled(bool(dataMenu) && !game.coming_soon);
  auto* tools=new QHBoxLayout;
  tools->addWidget(label(tr("导入与复制","Import and copy","インポート・コピー","가져오기 및 복사")+"  ·  "+context->text()),1);
  tools->addWidget(more);
  locations->addLayout(tools);
  auto* paths=new DataSettings(&page,locations,root,language);
  collect.emplace_back([paths](auto& changes){paths->Append(changes);});
  auto* report=addTab();
  if(!failure.isEmpty())report->addWidget(label(failure.simplified(),"field"));
  auto* logRow=new QHBoxLayout;
  auto* logs=new QComboBox;
  logs->setObjectName("feedbackLogs");
  logs->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  auto* omit=button(tr("移除","Remove","外す","제거"));
  logs->addItem(tr("不附加日志","No log","ログなし","로그 없음"));
  std::vector<Run> runs;
  report->addWidget(label(tr("日志（可选）","Log (optional)","ログ（任意）","로그 (선택)"),"group"));
  try {
#ifdef _WIN32
    runs=reports::Recent(root);
#else
    runs=reports::RecentSessions(root);
#endif
    for(const auto& run:runs) {
      logs->addItem(QString::fromStdString(run.game)+"  ·  "+PathText(LogPath(run).filename()));
      if(!logs->currentIndex() && run.game==game.id)logs->setCurrentIndex(logs->count()-1);
    }
    if(!logs->currentIndex() && !game.coming_soon && game.backend!="external") {
      logs->addItem(QString::fromStdString(std::string(game.id))+"  ·  "+
                    tr("游戏数据检查","Game data check","ゲームデータの確認","게임 데이터 확인"),true);
      logs->setCurrentIndex(logs->count()-1);
    }
  } catch(const std::exception& error) { report->addWidget(label(QString::fromUtf8(error.what()))); }
  logRow->addWidget(logs,1);logRow->addWidget(omit);
  report->addLayout(logRow);
  report->addWidget(label(tr("文件（可选）","File (optional)","ファイル（任意）","파일 (선택)"),"group"));
  auto* fileRow=new QHBoxLayout;
  auto* browse=button(tr("选择文件…","Choose file…","ファイル選択…","파일 선택…"));
  auto* path=label({});
  auto* remove=button(omit->text());
  remove->hide();
  fileRow->addWidget(browse);fileRow->addWidget(path,1);fileRow->addWidget(remove);
  report->addLayout(fileRow);
  report->addWidget(label(tr("填写内容（必填）","Description (required)","内容（必須）","내용 (필수)"),"group"));
  auto* note=new QPlainTextEdit;
  note->setObjectName("feedbackText");
  report->setSpacing(8);
  note->setPlaceholderText(tr("请简要说明您遇到的问题或需求。","Briefly describe your problem or request.","問題やご要望を簡潔にご記入ください。","문제나 요청 사항을 간단히 적어 주세요."));
  note->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
  note->setMinimumHeight(80);
  report->addWidget(note,1);
  auto* submit=button(tr("提交反馈","Send feedback","送信","의견 보내기"),"submit");
  submit->setEnabled(false);
  auto* count=label("0 / 8000 B");
  auto* sendLine=new QHBoxLayout;
  sendLine->addWidget(count);sendLine->addStretch();sendLine->addWidget(submit);
  body->addLayout(sendLine);
  auto* info=label(tr("提交前请确认所选日志和文件不含敏感信息。","Check logs and files for private information before sending.","送信前にログとファイルに個人情報がないか確認してください。","보내기 전에 로그와 파일에 개인 정보가 없는지 확인하세요."));
  info->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
  body->addWidget(info);
  QString attachment;
  omit->setEnabled(logs->currentIndex()>0);
  QObject::connect(logs,&QComboBox::currentIndexChanged,&page,[=](int i){omit->setEnabled(i>0);});
  QObject::connect(omit,&QPushButton::clicked,&page,[&]{logs->setCurrentIndex(0);});
  QObject::connect(remove,&QPushButton::clicked,&page,[&]{attachment.clear();path->clear();remove->hide();});
  QObject::connect(browse,&QPushButton::clicked,&page,[&]{
    FilePicker dialog(&page,language,Sheet(Colors()),browse->text(),FilePicker::File);
    if(dialog.exec()!=QDialog::Accepted || dialog.selectedFiles().isEmpty())return;
    attachment=dialog.selectedFiles().front();
    path->setText(QFileInfo(attachment).fileName());path->setToolTip(attachment);remove->show();
  });
  QObject::connect(note,&QPlainTextEdit::textChanged,&page,[&]{
    const auto bytes=note->toPlainText().trimmed().toUtf8().size();
    count->setText(QString::number(bytes)+" / 8000 B");
    submit->setEnabled(bytes>0 && bytes<=8000);
  });
  QTimer check;
  std::future<Delivery> upload;
  QStringList receipts;
  QObject::connect(submit,&QPushButton::clicked,&page,[&]{
    auto text=note->toPlainText().trimmed().toStdString();
    if(text.empty() || text.size()>8000 || page.sending)return;
    std::optional<Run> run;
    const bool dataCheck=logs->currentData().toBool();
    if(!dataCheck && logs->currentIndex()>0)run=runs.at(logs->currentIndex()-1);
    try {
      upload=std::async(std::launch::async,Deliver,root,index,run,dataCheck,fs::u8path(attachment.toStdString()),text);
    } catch(const std::exception& e) {info->setText(QString::fromUtf8(e.what()));return;}
    info->setText(tr("正在提交…","Sending…","送信中…","보내는 중…"));
    page.sending=true;
    page.setEnabled(false);
    check.start(100);
  });
  QObject::connect(&check,&QTimer::timeout,&page,[&]{
    if(upload.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    check.stop();
    auto result=upload.get();
    page.sending=false;
    page.setEnabled(true);
    receipts.append(result.receipts);
    if(result.sentLog)logs->setCurrentIndex(0);
    auto msg=receipts.isEmpty()?QString():tr("回执 ","Receipt ","受付番号 ","접수 번호 ")+receipts.join(" / ");
    if(result.error.isEmpty()){
      note->clear();remove->click();receipts.clear();
      info->setText(tr("提交成功。","Sent. ","送信しました。","보냈습니다. ")+msg);
    } else info->setText(msg+" "+result.error);
  });
  auto* community=addTab();
  community->addWidget(label(tr("社区排行榜","Community rankings","オンラインランキング","온라인 랭킹"),"group"));
  toggle(community,tr("启用社区服务","Enable community services","コミュニティ機能を有効化","커뮤니티 기능 사용"),
         "community","enabled",shared.community_enabled);
  community->addWidget(label(tr("在游戏详情页查看排行榜并下载 Replay。","Browse rankings and download replays from game details.",
      "ゲーム詳細でランキングの閲覧とリプレイのダウンロードができます。","게임 상세 정보에서 랭킹을 보고 리플레이를 다운로드할 수 있습니다.")));
  divider(community);
  community->addWidget(label(tr("在线项目目录","Online project catalogue","オンラインプロジェクト一覧","온라인 프로젝트 목록"),"group"));
  community->addWidget(label(tr("自动检查更新时同步目录。重启启动器后，新项目会出现在游戏库或对应游戏的版本列表中。安装前请确认项目来源。",
      "The catalogue syncs with update checks. Restart to see new games and versions. Review each source before installing.",
      "更新確認時に一覧を同期します。再起動すると新しい作品やバージョンが表示されます。インストール前に配布元をご確認ください。","목록은 업데이트 확인 때 동기화됩니다. 새 게임과 버전을 보려면 다시 시작하세요. 설치 전에 각 배포처를 확인하세요.")));
  auto* refresh=button(tr("刷新项目目录","Refresh catalogue","一覧を更新","목록 새로 고침"));
  refresh->setObjectName("refreshCatalogue");
  community->addWidget(refresh,0,Qt::AlignLeft);
  auto* catalogueInfo=label({});
  community->addWidget(catalogueInfo);
  community->addStretch();
  auto* timer=new QTimer(&page);
  std::shared_future<CatalogueStatus> sync;
  QObject::connect(refresh,&QPushButton::clicked,&page,[&]{
    refresh->setEnabled(false);
    catalogueInfo->setText(tr("正在同步…","Syncing…","同期中…","동기화 중…"));
    sync=RefreshCatalogue(root,true);
    timer->start(100);
  });
  QObject::connect(timer,&QTimer::timeout,&page,[&]{
    if(sync.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    timer->stop();
    refresh->setEnabled(true);
    switch(sync.get()) {
      case CatalogueStatus::Updated: catalogueInfo->setText(tr("目录已更新，重启启动器后生效。","Catalogue updated. Restart to apply.","更新しました。再起動後に反映されます。","목록을 업데이트했습니다. 다시 시작하면 적용됩니다."));break;
      case CatalogueStatus::Current: catalogueInfo->setText(tr("已是最新目录。","Catalogue is current.","一覧は最新です。","목록이 최신 상태입니다."));break;
      case CatalogueStatus::Disabled: catalogueInfo->setText(tr("未设置目录地址。","No catalogue URL configured.","一覧の URL が未設定です。","목록 URL이 설정되지 않았습니다."));break;
      default: catalogueInfo->setText(tr("无法更新，已保留本地目录。请检查网络和注册文件。","Update failed. Local catalogue retained. Check your network and manifest.","更新できません。ローカル一覧を保持しました。通信と登録ファイルをご確認ください。","업데이트하지 못했습니다. 로컬 목록을 유지합니다. 네트워크와 매니페스트를 확인하세요."));
    }
  });
  SettingsResult result=SettingsResult::Back;
  auto* backups=addTab();
  backups->addWidget(label(tr("存档与设置","Saves and settings","セーブと設定","세이브와 설정"),"group"));
  backups->addWidget(label(tr("包含配置、EVAC 档案、下载录像、街机移植版、eandis 与已识别的 cerroverb 存档，以及接入 SDK 的托管存档。其他项目的独立存档请另行备份。",
      "Includes settings, EVAC profiles, replays, arcade ports, eandis, detected cerroverb saves and SDK-managed saves. Back up other external saves separately.",
      "設定、EVAC のセーブ、リプレイ、移植版、eandis、検出した cerroverb と SDK 管理のセーブが対象です。その他の外部データは別途保存してください。","설정, EVAC 프로필, 리플레이, 아케이드 이식판, eandis, 감지된 cerroverb 세이브와 SDK가 관리하는 세이브가 포함됩니다. 그 밖의 외부 세이브는 따로 백업하세요.")));
  auto* create=button(tr("立即备份","Back up now","今すぐバックアップ","지금 백업"),"primary");
  auto* browseBackups=button(tr("打开备份目录","Open backups","保存先を開く","백업 폴더 열기"));
  auto* restore=button(tr("恢复或导入备份…","Restore or import…","復元・インポート…","복원 또는 가져오기…"));
  for(auto* b:{create,browseBackups,restore})backups->addWidget(b,0,Qt::AlignLeft);
  divider(backups);
  bool saveSection=false;
  for(const auto& p:nativeRegistry.providers) {
    if(!p.managedSaves || !p.builds.contains(kProviderTarget))continue;
    if(!saveSection) {
      saveSection=true;
      backups->addWidget(label(tr("第三方存档目录","Provider save folders","外部版のセーブ先","외부 버전 세이브 폴더"),"group"));
      backups->addWidget(label(tr("同一游戏、格式相同的版本可选用同一个目录。选择后直接读写该目录，不合并或覆盖旧档。切换前请先备份。",
        "Compatible versions can use the same folder. Switching does not merge files. Back up before sharing.",
        "同じ作品で形式が一致する場合は保存先を共有できます。データは統合されません。事前にバックアップしてください。","호환되는 버전은 같은 폴더를 쓸 수 있습니다. 전환해도 파일은 합쳐지지 않습니다. 공유하기 전에 백업하세요.")));
    }
    QStringList names{tr("独立目录","Own folder","専用フォルダー","전용 폴더")};
    std::vector<std::string> ids{""};
    const auto section="provider."+p.id;
    const auto* saved=ini.Get(section,"save_owner");
    int selected=0;
    for(const auto& other:nativeRegistry.providers)if(other.id!=p.id && CompatibleSaves(p,other)) {
      if(saved && saved->text==other.id)selected=int(ids.size());
      names<<QString::fromStdString(other.id);
      ids.push_back(other.id);
    }
    if(saved && !saved->text.empty() && saved->text!=p.id && !selected) {
      selected=int(ids.size());
      names<<tr("目录不兼容，请重选","Incompatible, reselect","非互換・再選択","호환되지 않음, 다시 선택");
      ids.push_back(saved->text);
    }
    auto* owner=combo(backups,QString::fromStdString(p.id+"  ·  "+p.saveFormat),names,selected);
    owner->setObjectName(QString::fromStdString(section+".save_owner"));
    owner->setEnabled(ids.size()>1);
    bind(owner,section,"save_owner",std::move(ids));
  }
  if(saveSection)divider(backups);
  backups->addWidget(label(tr("第三方程序回退","Roll back external programs","外部プログラムの復元","외부 프로그램 되돌리기"),"group"));
  backups->addWidget(label(tr("将可信的 Release 压缩包拖到主窗口可离线安装。更新前保留上一版程序，回退不改动存档。",
    "Drop a trusted release archive on the library to install offline. Rollback swaps programs without changing saves.",
    "信頼できる配布ファイルをメイン画面にドロップしてインストールできます。復元時にセーブは変更されません。","신뢰할 수 있는 릴리스 압축 파일을 라이브러리에 끌어다 놓으면 오프라인으로 설치됩니다. 되돌리기는 세이브를 바꾸지 않고 프로그램만 교체합니다.")));
  auto* backupInfo=label({});
  for(auto& entry:LauncherCatalogue())for(auto* p:GameProviders(entry.id))if(HasRollback(root,*p)) {
    auto* undo=button(QString::fromStdString(p->repository)+"   "+tr("回退","Roll back","前の版に戻す","되돌리기"));
    backups->addWidget(undo,0,Qt::AlignLeft);
    QObject::connect(undo,&QPushButton::clicked,&page,[&,p,undo]{
      if(providers.install)return;
      Notice confirm(&page,Sheet(Colors()),undo->text(),tr("交换当前版和上一个备份？","Swap the current program and the previous backup?","現在の版とバックアップを入れ替えますか？","현재 프로그램과 이전 백업을 맞바꿀까요?"));
      confirm.add(tr("回退","Roll back","復元","되돌리기"),true);
      confirm.add(tr("取消","Cancel","キャンセル","취소"));
      if(confirm.exec()!=QDialog::Accepted)return;
      try {
        RollbackPackage(root,*p);
        providers.RolledBack(root,*p);RefreshVersions();
        undo->setEnabled(false);
        backupInfo->setText(tr("已回退","Restored","復元しました","복원했습니다"));
      }catch(const std::exception& e){backupInfo->setText(QString::fromUtf8(e.what()));}
    });
  }
  backupInfo->setTextFormat(Qt::PlainText);
  backups->addWidget(backupInfo);
  backups->addStretch();
  QObject::connect(browseBackups,&QPushButton::clicked,&page,[&]{
    try {
      const auto dir=backup::Folder(root);
      fs::create_directories(dir);
      QDesktopServices::openUrl(QUrl::fromLocalFile(PathText(dir)));
    } catch(const std::exception& e){backupInfo->setText(QString::fromUtf8(e.what()));}
  });
  std::future<fs::path> copy;
  QTimer copying;
  bool restoring=false;
  auto beginCopy=[&](fs::path source) {
    restoring=!source.empty();
    try {
      copy=std::async(std::launch::async,[root,source]{
        return source.empty()?backup::Create(root):backup::Restore(root,source);
      });
      page.sending=true;
      page.setEnabled(false);
      backupInfo->setText(tr("正在复制并校验…","Copying and verifying…","コピーと検証中…","복사 및 검증 중…"));
      copying.start(100);
    }catch(const std::exception& e){backupInfo->setText(QString::fromUtf8(e.what()));}
  };
  QObject::connect(create,&QPushButton::clicked,&page,[&]{beginCopy({});});
  QObject::connect(restore,&QPushButton::clicked,&page,[&]{
    FilePicker picker(&page,language,Sheet(Colors()),restore->text(),FilePicker::Folder,PathText(root/"backups/players"));
    if(picker.exec()!=QDialog::Accepted || picker.selectedFiles().isEmpty())return;
    auto path=picker.selectedFiles().front();
    Notice confirm(&page,Sheet(Colors()),restore->text(),path+"\n\n"+tr(
      "仅导入可信的 EVAC 备份。将先备份当前存档与设置，再覆盖同名文件，包括受支持的第三方存档。其他文件保留，未保存的修改会丢失。恢复后请重启启动器。",
      "Use trusted EVAC backups only. Current saves and settings will be backed up first. Matching files will be replaced, other files kept. Unsaved edits will be lost. Restart after restoring.",
      "信頼できる EVAC バックアップのみ使用してください。現状を保存して同名ファイルを置換します。未保存の変更は失われます。復元後に再起動してください。","신뢰할 수 있는 EVAC 백업만 사용하세요. 현재 세이브와 설정을 먼저 백업합니다. 같은 이름의 파일은 교체되고 나머지 파일은 유지됩니다. 저장하지 않은 변경 내용은 사라집니다. 복원 후 다시 시작하세요."));
    confirm.add(tr("恢复","Restore","復元","복원"),true);
    confirm.add(tr("取消","Cancel","キャンセル","취소"));
    if(confirm.exec()==QDialog::Accepted)beginCopy(FromUtf8(path.toStdString()));
  });
  QObject::connect(&copying,&QTimer::timeout,&page,[&]{
    if(copy.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    copying.stop();page.sending=false;page.setEnabled(true);
    try {
      auto path=PathText(copy.get());
      if(!restoring){backupInfo->setText(path);return;}
      Notice done(&page,Sheet(Colors()),restore->text(),tr("已恢复，请重启。原数据备份在","Restored. Restart EVAC. Previous data saved in","復元しました。再起動してください。以前のデータ","복원했습니다. EVAC를 다시 시작하세요. 이전 데이터 저장 위치:")+ "\n"+path);
      done.add("OK");done.exec();
      result=SettingsResult::Restored;page.accept();
    } catch(const std::exception& e){backupInfo->setText(QString::fromUtf8(e.what()));}
  });
  QObject::connect(back,&QPushButton::clicked,&page,&QDialog::reject);
  QObject::connect(config,&QPushButton::clicked,&page,[&]{
    try {
      auto path=ConfigPath(root);
      if(openFile) {openFile(path);return;}
      if(QDesktopServices::openUrl(QUrl::fromLocalFile(PathText(path))))return;
    } catch(const std::exception& e) {
      status->setToolTip(QString::fromUtf8(e.what()));
    }
    status->setText(tr("无法打开配置文件","Cannot open the config file","設定ファイルを開けません","설정 파일을 열 수 없습니다"));
    status->show();
  });
  QObject::connect(more,&QPushButton::clicked,&page,[&]{
    try {
      status->hide();
      dataMenu(more);
      paths->Refresh();
    } catch(const std::exception& error) {
      status->setText(QString::fromUtf8(error.what()));
      status->show();
    }
    more->setFocus(Qt::PopupFocusReason);
  });
  QObject::connect(apply,&QPushButton::clicked,&page,[&]{
    try {
      std::vector<IniEdit> edits;
      for(auto& read:collect)read(edits);
      controls::AppendBindings(input,edits);
      // Data import can change data_dir while the settings draft stays open.
      const auto latest=Ini::ReadText(ConfigPath(root));
      if(latest!=before && !edits.empty()) {
        const auto current=Ini::Parse(latest);
        for(const auto& edit:edits) {
          const auto* old=ini.Get(edit.section,edit.key);
          const auto* now=current.Get(edit.section,edit.key);
          if((old && now && old->text==now->text) || (!old && !now))continue;
          if(edit.erase?!now:(now && now->text==edit.value))continue;
          status->setText(tr("此设置已在别处修改，请重新打开设置后再保存。","This setting changed elsewhere. Reopen settings before saving.",
                             "他の場所で変更されました。設定を開き直してください。","이 설정이 다른 곳에서 변경되었습니다. 저장하기 전에 설정을 다시 여세요.")+
                          "  "+QString::fromStdString(edit.section+"."+edit.key));
          status->show();
          return;
        }
      }
      const auto preview=Ini::Parse(EditIni(latest,edits));
      (void)ResolveSharedSettings(preview);
      for(const auto& g:Catalogue()){
        (void)ResolveSettings(preview,g.id);
        (void)ControllerMappings(preview,g.id);
      }
      if(!edits.empty())UpdateConfig(root,latest,edits);
      result=paths->Changed()?SettingsResult::DataSaved:SettingsResult::Saved;
      page.accept();
    } catch(const std::exception& error) {status->setText(QString::fromUtf8(error.what()));status->show();}
  });
  QObject::connect(group,&QButtonGroup::idClicked,&page,[&](int n){
    stack->setCurrentIndex(n);
    title->setText(headings[n]);
    for(auto* widget:std::array<QWidget*,3>{submit,info,count})widget->setVisible(n==4);
    if(n==3)paths->Refresh();
    context->setVisible(n==1);
    apply->setVisible(n!=4 && n!=6);
    status->hide();
  });
  for(auto* box:page.findChildren<QComboBox*>())new Chevron(box);
  group->button(failure.isEmpty()?0:4)->click();
  QEventLoop loop;
  QObject::connect(&page,&QDialog::finished,&loop,&QEventLoop::quit);
#ifdef _WIN32
  page.winId();
  page.windowHandle()->setParent(host.get());
  RECT bounds{};GetClientRect(owner,&bounds);
  auto child=reinterpret_cast<HWND>(page.winId());
  page.resize(qRound(bounds.right/page.devicePixelRatioF()),qRound(bounds.bottom/page.devicePixelRatioF()));
#else
  page.setGeometry(parent->rect());
#endif
  page.show();
  page.raise();
#ifdef _WIN32
  SetWindowPos(child,HWND_TOP,0,0,bounds.right,bounds.bottom,SWP_NOACTIVATE);
  SetFocus(child);
#endif
  group->button(failure.isEmpty()?0:4)->setFocus();
  loop.exec();
  page.hide();
#ifdef _WIN32
  if(IsWindow(owner))SetFocus(owner);
#else
  parent->setFocus();
#endif
  return result;
}
}
