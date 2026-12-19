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
#include <QFileDialog>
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
    QWidget#content, QMenu, QComboBox QAbstractItemView, QFileDialog { background:%3; }
    QWidget#content { border:1px solid %4; border-radius:16px; }
    QWidget#divider {background:%4;}
    QLabel#title {font-size:22px;font-weight:700;}
    QLabel#hint {color:%5;font-size:13px;}
    QLabel#group {font-size:16px;font-weight:600;}
    QPushButton,QComboBox,QLineEdit,QPlainTextEdit,QTableWidget {
      background:%3;border:1px solid %4;border-radius:7px;padding:7px 10px;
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
    QRadioButton {border-radius:7px;padding:7px 9px;border:1px solid %4;}
    QRadioButton::indicator {width:0;height:0;}
    QPlainTextEdit:focus,QComboBox:focus,QPushButton:focus,QTableWidget:focus {border:1px solid %9;}
    QScrollArea {border:0;}
    QScrollBar:vertical {background:transparent;width:10px;margin:0;}
    QScrollBar::handle:vertical {background:%5;border-radius:4px;min-height:28px;}
    QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;}
    QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:transparent;}
    QMenu {padding:6px;border:1px solid %4;border-radius:10px;}
    QMenu::item {padding:9px 28px 9px 14px;border-radius:6px;}
  )").arg(hex(c.text),hex(c.background),hex(c.card),hex(c.border),hex(c.muted_text),
          hex(c.action),hex(c.action_text),hex(c.hover),hex(c.selection));
}
// Draw the disclosure mark at the current device scale, including on the
// existing binding editor's combos. Keep mouse events on the control.
struct Chevron final:QWidget {
  explicit Chevron(QComboBox* box):QWidget(box) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    box->installEventFilter(this);
    resize(16,16);
    move(box->width()-23,(box->height()-16)/2);
  }
  bool eventFilter(QObject* obj,QEvent* event) override {
    if(event->type()==QEvent::Wheel) {
      event->ignore();
      return true;
    }
    if(event->type()==QEvent::Resize) {
      auto* w=static_cast<QWidget*>(obj);
      move(w->width()-23,(w->height()-16)/2);
    }
    return false;
  }
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(parentWidget()->palette().color(QPalette::Text),1.6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    p.drawPolyline(QPolygonF{{4,6},{8,10},{12,6}});
  }
};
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
Delivery Deliver(const fs::path& root,const std::string& id,const std::optional<Run>& log,
                 const fs::path& file,const std::string& message) {
  Delivery out;
  try {
    if(log) {
#ifdef _WIN32
      const auto archive=reports::Package(root,*log,message);
      const auto endpoint=ResolveSharedSettings(Ini::Load(ConfigPath(root))).endpoint;
      out.receipts<<QString::fromStdString(reports::Upload(endpoint,archive));
#else
      out.receipts<<QString::fromStdString(reports::SendLog(root,*log,message));
#endif
      out.sentLog=true;
    }
    if(!file.empty()) {
      auto progress=[](uint64_t,uint64_t){};
#ifdef _WIN32
      out.receipts<<QString::fromStdString(reports::UploadFile(root,id,file,message,progress));
#else
      reports::LinuxFileUpload transfer(root,id,file,message);
      out.receipts<<QString::fromStdString(transfer.Send(std::atomic_bool{false},progress));
#endif
    } else if(!log) {
      // The report API expects an archive. Its only file is the user's own text.
      QTemporaryDir temp;
      QFile text(temp.filePath("feedback.txt"));
      if(!temp.isValid() || !text.open(QIODevice::WriteOnly) ||
         text.write(message.data(),qint64(message.size()))!=qint64(message.size()) || !text.flush())
        throw std::runtime_error("Cannot prepare feedback");
      text.close();
      out.receipts<<QString::fromStdString(reports::SendMessageOnly(root,id,fs::u8path(text.fileName().toStdString()),message));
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
  const std::array codes{Language::Chinese,Language::English,Language::Japanese};
  int i=0;
  for(auto label:{"简体中文","English","日本語"}) {
    auto* item=menu.addAction(QString::fromUtf8(label));
    if(language==codes[i])menu.current=item;
    item->setData(i++);
  }
  auto* chosen=menu.exec(bottomRight-QPoint(menu.sizeHint().width(),-5));
  return chosen?chosen->data().toInt():-1;
}

LibraryRenderer::SettingsResult LibraryRenderer::SettingsPage(QWidget* parent,quintptr nativeOwner,
    const fs::path& root,size_t index,bool external,QString failure) {
  if(pageView)return SettingsResult::Back;
  const auto& game=LauncherCatalogue()[index];
  const auto before=Ini::ReadText(EnsureConfig(root));
  const auto ini=Ini::Parse(before);
  const auto shared=ResolveSharedSettings(Ini::Parse(WithPackageDisplayDefaults(root,before)));
  auto tr=[lang=language](const char* zh,const char* en,const char* ja) {
    return QString::fromUtf8(lang==Language::Chinese?zh:lang==Language::Japanese?ja:en);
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
  auto* back=button(tr("←  返回游戏库","←  Library","←  ライブラリ"));
  side->addWidget(back);
  side->addSpacing(22);
  auto* title=label({},"title");
  body->addWidget(title);
  auto* context=label(QString::fromStdString(std::string(game.DisplayName())));
  body->addWidget(context);
  auto* stack=new QStackedWidget;
  body->addWidget(stack,1);
  auto* status=label({});
  status->hide();
  body->addWidget(status);
  auto* apply=button(tr("保存设置","Save settings","設定を保存"),"primary");
  auto* footer=new QHBoxLayout;
  footer->addStretch();footer->addWidget(apply);
  body->addLayout(footer);
  auto* group=new QButtonGroup(&page);
  const std::array headings{tr("画面","Display","画面"),tr("输入设置","Input","入力設定"),
      tr("游戏设置","Game settings","ゲーム設定"),tr("反馈 / 提交 Bug","Feedback / Bug","ご意見・不具合")};
  for(int n=0;n<4;++n) {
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
    auto* choice=combo(panel,name,{tr("关闭","Off","オフ"),tr("开启","On","オン")},on);
    bind(choice,section,key,{"false","true"});
  };
  video->addWidget(label(tr("启动分辨率","Launch resolution","起動時の解像度"),"group"));
  const bool arcade=FindArcadeRecomp(game.id)!=nullptr;
  auto modes=GameDisplayChoices({shared.fullscreen,shared.window_width,shared.window_height},arcade);
  QStringList resolutions{tr("无边框全屏","Borderless fullscreen","ボーダーレス全画面")};
  int selectedMode=0;
  for(size_t i=1;i<modes.size();++i) {
    const auto [full,w,h]=modes[i];
    const auto ratio=w*9==h*16?"16:9":w*10==h*16?"16:10":"";
    resolutions<<(arcade?tr("窗口模式","Windowed","ウィンドウ"):QString("%1 × %2   %3").arg(w).arg(h).arg(ratio));
    if(!shared.fullscreen && shared.window_width==w && shared.window_height==h)selectedMode=int(i);
  }
  auto* resolution=combo(video,tr("游戏窗口","Game window","ゲームウィンドウ"),resolutions,selectedMode);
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
      "サイズはピクセル単位です。一部の移植版や外部プロジェクトは独自にウィンドウを管理します。")));
  video->addSpacing(10);
  video->addWidget(label(tr("画面同步与延迟","Sync and latency","同期と遅延"),"group"));
  toggle(video,tr("垂直同步","Vertical sync","垂直同期"),"display","vsync",shared.vsync);
  bind(combo(video,"NVIDIA Reflex",{tr("关闭","Off","オフ"),tr("自动","Auto","自動")},shared.xbox360_reflex),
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
  video->addWidget(label(tr("各游戏画面设置","Per-game display","ゲーム別の画面設定"),"group"));
  video->addWidget(label(tr("PS4 游戏可开启 NEO 模式，使用 PS4 Pro 的 1080p 合成输出。",
    "NEO mode enables PS4 Pro 1080p compositing for PS4 games.",
    "PS4 ゲームで NEO モードを有効にすると PS4 Pro の 1080p 合成出力を使用します。")));
  auto* input=controls::InputPanel(stack,root,game,language,!external && !FindArcadeRecomp(game.id));
  input->setObjectName("inputPanel");
  stack->addWidget(input);
  auto* games=addTab();
  const auto inherit=tr("跟随全局","Use global","共通設定");
  bool firstGame=true;
  for(const auto& entry:LauncherCatalogue()) {
    auto id=std::string(entry.id);
    if(FindArcadeRecomp(id))continue;
    const auto section="game."+id;
    const auto name=QString::fromStdString(std::string(entry.DisplayName()));
    auto cfg=ResolveSettings(ini,id);
    if(id=="sdoj" || id=="espgaluda2" || id=="guwange") {
      if(!firstGame)divider(games);
      firstGame=false;
      games->addWidget(label(name,"group"));
      QStringList names;
      std::vector<std::string> values;
      const int current=id=="sdoj"?cfg.sdoj_frame_delay:id=="espgaluda2"?cfg.g2_frame_delay:cfg.guwange_post_swap_wait?0:2;
      const int last=id=="sdoj"?3:2;
      for(int i=0;i<=last;++i) {
        if(id=="guwange" && i==1)continue;
        values.push_back(std::to_string(i));
        names<<QString::number(i)+"   "+(i==0?tr("默认","Default","初期値"):i==last?tr("原始时序","Original","オリジナル"):
             i==1?tr("低延迟","Low latency","低遅延"):tr("均衡","Balanced","バランス"));
      }
      bind(combo(games,tr("帧延迟","Frame delay","フレーム遅延"),names,id=="guwange" && current?1:current),section,"frame_delay",values);
    }
#ifdef _WIN32
    if(id=="sdoj") {
      const auto backend=SdojInputBackend(ini);
      bind(combo(games,tr("eandis 手柄输入","eandis controller","eandis 入力"),
          {tr("自动","Automatic","自動"),"XInput","SDL"},backend=="sdl"?2:backend=="xinput"?1:0),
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
    auto* local=column(tr("分辨率","Resolution","解像度"),5);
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
    auto* sync=column(tr("垂直同步","VSync","垂直同期"),4);
    sync->addItems({inherit,tr("关闭","Off","オフ"),tr("开启","On","オン")});
    sync->setCurrentIndex(ini.Get(ds,"vsync")?1+int(cfg.vsync):0);
    bind(sync,ds,"vsync",{"","false","true"});
    if(entry.backend=="ps4") {
      auto* neo=column(tr("NEO 模式","NEO mode","NEO モード"),3);
      neo->addItems({tr("关闭","Off","オフ"),tr("开启","On","オン")});
      neo->setCurrentIndex(cfg.neo);
      bind(neo,section,"neo",{"false","true"});
    } else line->addStretch(3);
  }
  video->addStretch();
  divider(games);
  games->addWidget(label(tr("以上为 EVAC 内置版本设置。第三方版本可能有独立配置。",
    "These settings apply to EVAC builds. External projects may use their own configuration.",
    "EVAC 内蔵版の設定です。外部版には独自の設定がある場合があります。")));
  games->addStretch();
  auto* links=new QHBoxLayout;
  auto* data=button(tr("当前游戏数据…","Current game data…","現在のゲームデータ…"));
  auto* config=button(tr("打开配置文件","Open config file","設定ファイルを開く"));
  links->addWidget(data);links->addWidget(config);links->addStretch();
  games->addLayout(links);
  auto* report=addTab();
  if(!failure.isEmpty())report->addWidget(label(failure.simplified(),"field"));
  auto* logRow=new QHBoxLayout;
  auto* logs=new QComboBox;
  logs->setObjectName("feedbackLogs");
  logs->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  auto* omit=button(tr("移除","Remove","外す"));
  logs->addItem(tr("不附加日志","No log","ログなし"));
  std::vector<Run> runs;
  report->addWidget(label(tr("日志（可选）","Log (optional)","ログ（任意）"),"group"));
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
  } catch(const std::exception& error) { report->addWidget(label(QString::fromUtf8(error.what()))); }
  logRow->addWidget(logs,1);logRow->addWidget(omit);
  report->addLayout(logRow);
  report->addWidget(label(tr("文件（可选）","File (optional)","ファイル（任意）"),"group"));
  auto* fileRow=new QHBoxLayout;
  auto* browse=button(tr("选择文件…","Choose file…","ファイル選択…"));
  auto* path=label({});
  auto* remove=button(omit->text());
  remove->hide();
  fileRow->addWidget(browse);fileRow->addWidget(path,1);fileRow->addWidget(remove);
  report->addLayout(fileRow);
  report->addWidget(label(tr("填写内容（必填）","Description (required)","内容（必須）"),"group"));
  auto* note=new QPlainTextEdit;
  note->setObjectName("feedbackText");
  report->setSpacing(8);
  note->setPlaceholderText(tr("请简要说明您遇到的问题或需求。","Briefly describe your problem or request.","問題やご要望を簡潔にご記入ください。"));
  note->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
  note->setMinimumHeight(80);
  report->addWidget(note,1);
  auto* submit=button(tr("提交反馈","Send feedback","送信"),"submit");
  submit->setEnabled(false);
  auto* count=label("0 / 8000 B");
  auto* sendLine=new QHBoxLayout;
  sendLine->addWidget(count);sendLine->addStretch();sendLine->addWidget(submit);
  body->addLayout(sendLine);
  auto* info=label(tr("提交前请确认所选日志和文件不含敏感信息。","Check logs and files for private information before sending.","送信前にログとファイルに個人情報がないか確認してください。"));
  info->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
  body->addWidget(info);
  QString attachment;
  omit->setEnabled(logs->currentIndex()>0);
  QObject::connect(logs,&QComboBox::currentIndexChanged,&page,[=](int i){omit->setEnabled(i>0);});
  QObject::connect(omit,&QPushButton::clicked,&page,[&]{logs->setCurrentIndex(0);});
  QObject::connect(remove,&QPushButton::clicked,&page,[&]{attachment.clear();path->clear();remove->hide();});
  QObject::connect(browse,&QPushButton::clicked,&page,[&]{
    QFileDialog dialog(&page,browse->text());
    dialog.setOption(QFileDialog::DontUseNativeDialog);
    dialog.setWindowFlag(Qt::FramelessWindowHint);
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setStyleSheet(Sheet(Colors()));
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
    if(logs->currentIndex()>0)run=runs.at(logs->currentIndex()-1);
    const std::string id=run?run->game:std::string(game.id);
    try {
      upload=std::async(std::launch::async,Deliver,root,id,run,fs::u8path(attachment.toStdString()),text);
    } catch(const std::exception& e) {info->setText(QString::fromUtf8(e.what()));return;}
    info->setText(tr("正在提交…","Sending…","送信中…"));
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
    auto msg=receipts.isEmpty()?QString():tr("回执 ","Receipt ","受付番号 ")+receipts.join(" / ");
    if(result.error.isEmpty()){
      note->clear();remove->click();receipts.clear();
      info->setText(tr("提交成功。","Sent. ","送信しました。")+msg);
    } else info->setText(msg+" "+result.error);
  });
  SettingsResult result=SettingsResult::Back;
  QObject::connect(back,&QPushButton::clicked,&page,&QDialog::reject);
  QObject::connect(config,&QPushButton::clicked,&page,[&]{result=SettingsResult::Config;page.accept();});
  QObject::connect(data,&QPushButton::clicked,&page,[&]{result=SettingsResult::Data;page.accept();});
  QObject::connect(apply,&QPushButton::clicked,&page,[&]{
    try {
      std::vector<IniEdit> edits;
      for(auto& read:collect)read(edits);
      controls::AppendBindings(input,edits);
      const auto preview=Ini::Parse(EditIni(before,edits));
      (void)ResolveSharedSettings(preview);
      for(const auto& g:Catalogue()){
        (void)ResolveSettings(preview,g.id);
        (void)ControllerMappings(preview,g.id);
      }
      if(!edits.empty())UpdateConfig(root,before,edits);
      result=SettingsResult::Saved;
      page.accept();
    } catch(const std::exception& error) {status->setText(QString::fromUtf8(error.what()));status->show();}
  });
  QObject::connect(group,&QButtonGroup::idClicked,&page,[&](int n){
    stack->setCurrentIndex(n);
    title->setText(headings[n]);
    for(auto* widget:std::array<QWidget*,3>{submit,info,count})widget->setVisible(n==3);
    context->setVisible(n==1);
    apply->setVisible(n!=3);
    status->hide();
  });
  for(auto* box:page.findChildren<QComboBox*>())new Chevron(box);
  group->button(failure.isEmpty()?0:3)->click();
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
  group->button(failure.isEmpty()?0:3)->setFocus();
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
