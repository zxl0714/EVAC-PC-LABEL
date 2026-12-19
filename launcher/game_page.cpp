#include "library_view.h"
#include "guide_sections.h"
#include "external_link_icon.h"
#include <QWheelEvent>
#include <QScrollBar>
#include <QApplication>
#include <QClipboard>
#include <QBoxLayout>
#include <QGridLayout>
#include <QDesktopServices>
#include <QDialog>
#include <QEventLoop>
#include <QKeyEvent>
#include <QScopedValueRollback>
#include <QLabel>
#include <QTabBar>
#include <QSignalBlocker>
#include <QFrame>
#include <QVariant>
#include <QPushButton>
#include <QScrollArea>
#include <QScreen>
#include <QUrl>
#include <QWindow>
#ifdef _WIN32
#include <windows.h>
#include <ole2.h>
#endif

namespace cave::launcher {
namespace {
// QLabel centers the line box, including font ascent and descent. Center
// the rendered pixels instead, keeping the original label for accessibility.
class PlatformBadge final : public QLabel {
 public:
  PlatformBadge(const QString& os,bool supported,bool dark):QLabel(os),darkCard(dark) {
    setEnabled(supported);
    setObjectName("platform");
    setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
  }
  QSize sizeHint() const override {
    return {fontMetrics().horizontalAdvance(text())+18,fontMetrics().height()+7};
  }
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    const auto device=painter.deviceTransform();
    const auto scale=device.m11();
    auto face=font();
    face.setPixelSize(qRound(face.pixelSize()*scale));
    if(ink.isNull() || cachedFont!=face) {
      cachedFont=face;
      const auto color=isEnabled()?qRgb(255,255,255):darkCard?qRgb(157,166,175):qRgb(126,136,146);
      ink=LabelInk(face,text(),color);
    }
    const auto pixels=device.mapRect(QRectF(rect())).toRect();
    const auto logical=device.inverted();
    painter.setRenderHint(QPainter::Antialiasing);
    auto bounds=logical.mapRect(QRectF(pixels));
    if(isEnabled()) {
      painter.setPen(Qt::NoPen);
      painter.setBrush(QColor(text()=="Windows"?"#1765b5":"#99530b"));
    } else {
      const int stroke=std::max(1,qRound(scale));
      QPen outline(QColor(darkCard?"#59636d":"#cdd3d9"));
      outline.setWidthF(stroke/scale);
      painter.setPen(outline);
      painter.setBrush(Qt::NoBrush);
      bounds=logical.mapRect(QRectF(pixels).adjusted(stroke*.5,stroke*.5,-stroke*.5,-stroke*.5));
    }
    painter.drawRoundedRect(bounds,5,5);
    const auto origin=pixels.topLeft()+QPoint((pixels.width()-ink.width())/2,(pixels.height()-ink.height())/2);
    painter.drawImage(logical.mapRect(QRectF(origin,ink.size())),ink);
  }
 private:
  const bool darkCard;
  QFont cachedFont;
  QImage ink;
};
// The library owns this view. Keep focus and navigation inside it while it
// covers the library, including when its host is a foreign Win32 window.
class DetailView final : public QDialog {
 public:
  DetailView(QWidget* parent,LibraryRenderer& renderer):QDialog(parent),renderer(renderer) {
    setWindowFlags(parent?Qt::Widget:Qt::FramelessWindowHint);
    setAttribute(Qt::WA_QuitOnClose,false);
    setAttribute(Qt::WA_StyledBackground);
  }
  void Navigate(MenuKey key) {
    auto* area=findChild<QScrollArea*>();
    auto* bar=area->verticalScrollBar();
    auto* current=focusWidget();
    if(key==MenuKey::Back){reject();return;}
    if(key==MenuKey::Up || key==MenuKey::Down) {
      bar->setValue(bar->value()+(key==MenuKey::Down?1:-1)*std::max(48,bar->pageStep()/6));
      return;
    }
    if(key==MenuKey::Confirm) {
      if(auto* b=qobject_cast<QPushButton*>(current))b->click();
      return;
    }
    if(key==MenuKey::Left || key==MenuKey::Right) {
      if(auto* tabs=qobject_cast<QTabBar*>(current)) {
        tabs->setCurrentIndex((tabs->currentIndex()+(key==MenuKey::Right?1:-1)+tabs->count())%tabs->count());
        area->ensureWidgetVisible(tabs);
        return;
      }
    }
    if(key==MenuKey::Details || key==MenuKey::Left || key==MenuKey::Right) {
      auto* next=current?current:this;
      for(auto* first=next;;) {
        next=key==MenuKey::Left?next->previousInFocusChain():next->nextInFocusChain();
        if(next==first)break;
        if(isAncestorOf(next) && next->isVisible() && next->isEnabled() &&
           (qobject_cast<QPushButton*>(next)||qobject_cast<QTabBar*>(next))) {
          next->setFocus(Qt::TabFocusReason);
          if(area->isAncestorOf(next))area->ensureWidgetVisible(next);
          break;
        }
      }
    }
  }
 private:
  LibraryRenderer& renderer;
  bool eventFilter(QObject* object,QEvent* event) override {
    if(parentWidget() && object==parentWidget() && event->type()==QEvent::Resize)
      setGeometry(parentWidget()->rect());
    if(event->type()==QEvent::KeyPress && renderer.pageView==this &&
       (object==this || object==parentWidget() || isAncestorOf(qobject_cast<QWidget*>(object)))) {
      auto* input=static_cast<QKeyEvent*>(event);
      if(input->matches(QKeySequence::Copy) && renderer.CopyGuideSelection())return true;
      switch(input->key()) {
        case Qt::Key_Escape:reject();return true;
        case Qt::Key_Tab:Navigate(MenuKey::Details);return true;
        case Qt::Key_F1:if(!input->isAutoRepeat())Navigate(MenuKey::Details);return true;
        case Qt::Key_Up:Navigate(MenuKey::Up);return true;
        case Qt::Key_Down:Navigate(MenuKey::Down);return true;
        case Qt::Key_PageUp:case Qt::Key_PageDown:{
          auto* bar=findChild<QScrollArea*>()->verticalScrollBar();
          bar->triggerAction(input->key()==Qt::Key_PageUp?QAbstractSlider::SliderPageStepSub:QAbstractSlider::SliderPageStepAdd);
          return true;}
        case Qt::Key_Return:case Qt::Key_Enter:if(!input->isAutoRepeat())Navigate(MenuKey::Confirm);return true;
      }
    }
    return QDialog::eventFilter(object,event);
  }
};
// Deliver wheel input directly to the page even when a tab bar overflows.
class GuideScrollArea final : public QScrollArea {
  bool eventFilter(QObject* watched,QEvent* event) override {
    if(event->type()==QEvent::Wheel && (qobject_cast<QTabBar*>(watched) || qobject_cast<QLabel*>(watched))) {
      QApplication::sendEvent(verticalScrollBar(),event);
      event->accept();
      return true;
    }
    return QScrollArea::eventFilter(watched,event);
  }
};
}
bool LibraryRenderer::CopyGuideSelection() const {
  auto* manual=pageView?pageView->findChild<QLabel*>("manual"):nullptr;
  if(!manual || !manual->isVisible() || !manual->hasSelectedText())return false;
  auto text=manual->selectedText();
  text.replace(QChar::ParagraphSeparator,'\n').replace(QChar::LineSeparator,'\n');
  text.replace(QChar(0xfdd0),'\t').replace(QChar(0xfdd1),'\n');
  QApplication::clipboard()->setText(text);
#ifdef _WIN32
  // Materialize the text before the embedded page leaves its Qt event loop.
  if(QApplication::clipboard()->ownsClipboard())OleFlushClipboard();
#endif
  return true;
}
void LibraryRenderer::PageInput(MenuKey key) {
  if(!pageView || key==MenuKey::None)return;
  if(auto* view=dynamic_cast<DetailView*>(pageView))view->Navigate(key);
  else if(key==MenuKey::Back)pageView->reject();
}
std::optional<VersionAction> LibraryRenderer::GamePage(QWidget* parent,quintptr nativeOwner,size_t index,const Row& row,bool eandis,bool big) {
  if(pageView)return {};
  const auto& game=LauncherCatalogue()[index];
  const auto actions=VersionActions(game,row,eandis);
  const auto& palette=big?kDarkDesktop:Colors();
  const auto tr=[&](const wchar_t* key){return QString::fromWCharArray(T(key));};
  const auto name=QString::fromStdString(std::string(game.DisplayName()));
  const auto color=[](QRgb rgb){return QColor::fromRgb(rgb).name();};
#ifdef _WIN32
  const auto owner=reinterpret_cast<HWND>(nativeOwner);
  std::unique_ptr<QWindow> host(QWindow::fromWinId(WId(nativeOwner)));
#else
  (void)nativeOwner;
#endif
  DetailView page(parent,*this);
  QScopedValueRollback<QDialog*> active(pageView,&page);
  const auto pageFont=LauncherFont(language);
  page.setFont(pageFont);
  page.setWindowTitle(tr(L"游戏详情")+" · "+name);
  page.setObjectName("gamePage");
  page.setStyleSheet(QStringLiteral(R"(
    QWidget {font-family:"%10"}
    QDialog, QScrollArea, QWidget#body {background:%1; border:0}
    QLabel, QPushButton, QTabBar {color:%2; font-size:14px}
    QLabel#title {font-size:22px; font-weight:600}
    QLabel#label {font-size:13px; font-weight:600; color:%3}
    QLabel#sub, QLabel#unsupported {font-size:12px; color:%4}
    QLabel#manual {font-size:16px; padding-bottom:8px}
    QLabel#section {font-size:18px; font-weight:700; color:%2}
    QLabel#platform {font-size:12px; font-weight:600}
    QFrame#navigation {background:%5; border-bottom:1px solid %6}
    QFrame#panel {background:%5; border:1px solid %6; border-radius:10px}
    QTabBar {background:transparent; border:none}
    QTabBar::tab {padding:8px 15px; color:%4; border-bottom:3px solid transparent}
    QTabBar::tab:hover:!selected {background:%7; color:%3}
    QTabBar::tab:selected {border-bottom:3px solid %3; color:%3; font-weight:600}
    QTabBar#guideEditions::tab:selected:focus {background:%7}
    QTabBar#guideModes::tab {border:0; margin-right:6px; border-radius:6px; background:%5; padding:7px 14px}
    QTabBar#guideModes::tab:selected, QPushButton#primary {background:%8; color:%9}
    QTabBar#guideModes::tab:hover:!selected {background:%7}
    QPushButton {border:1px solid %6; background:%5; padding:7px 12px; border-radius:6px}
    QPushButton:focus {border:1px solid %3}
    QPushButton:disabled {color:%4; background:%1}
    QPushButton#link {color:%3; border:0; padding:4px; background:transparent}
    QPushButton#link:hover {text-decoration:underline}
  )").arg(color(palette.background),color(palette.text),color(palette.accent),color(palette.muted_text),
          color(palette.card),color(palette.border),color(palette.hover),color(palette.action),color(palette.action_text)).arg(pageFont.family()));
  if(big)page.setStyleSheet(page.styleSheet()+QStringLiteral(R"(
    QLabel, QPushButton, QTabBar {font-size:18px}
    QLabel#title {font-size:28px}
    QLabel#label, QLabel#sub, QLabel#unsupported {font-size:16px}
    QLabel#manual {font-size:20px}
    QLabel#section {font-size:22px}
    QLabel#platform {font-size:15px}
    QPushButton:focus {background:%1;color:%2}
    QTabBar::tab:selected:focus {background:%1;color:%2}
  )").arg(color(palette.action),color(palette.action_text)));
  auto* outer=new QVBoxLayout(&page);
  outer->setContentsMargins(0,0,0,0);
  outer->setSpacing(0);
  auto* navigation=new QFrame;
  navigation->setObjectName("navigation");
  auto* navigationRow=new QHBoxLayout(navigation);
  navigationRow->setSpacing(18);
  outer->addWidget(navigation);
  auto* scroll=new GuideScrollArea;
  scroll->verticalScrollBar()->setStyleSheet(ScrollBarStyle(palette));
  scroll->setWidgetResizable(true);
  auto* body=new QWidget;
  body->setObjectName("body");
  scroll->setWidget(body);
  outer->addWidget(scroll,1);
  auto* stack=new QVBoxLayout(body);
  stack->setContentsMargins(24,22,24,22);
  stack->setSpacing(14);
  auto label=[](QBoxLayout* box,const QString& text,const char* style,bool wrap=false){
    auto* w=new QLabel;
    w->setTextFormat(Qt::PlainText);
    w->setObjectName(style);
    w->setWordWrap(wrap);
    w->setText(text);
    box->addWidget(w);
    return w;
  };
  auto button=[](QBoxLayout* box,const QString& text,const char* style){
    auto* b=new QPushButton(text);
    b->setObjectName(style);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    box->addWidget(b);
    return b;
  };
  const int linkSize=big?20:16;
  QIcon linkIcon;
  for(double scale:{1.0,1.5,2.0}) {
    const int pixels=qRound(linkSize*scale);
    QPixmap image(pixels,pixels);
    image.fill(Qt::transparent);
    image.setDevicePixelRatio(scale);
    QPainter painter(&image);
    painter.scale(linkSize/16.0,linkSize/16.0);
    DrawExternalLinkIcon(painter,{1,1},palette.accent);
    painter.end();
    linkIcon.addPixmap(image);
  }
  auto link=[&](QBoxLayout* box,const QString& title,const QString& url){
    auto* b=button(box,title,"link");
    b->setLayoutDirection(Qt::RightToLeft); // Place the icon after the link text.
    b->setIconSize({linkSize,linkSize});
    b->setIcon(linkIcon);
    b->setToolTip(url);
    QObject::connect(b,&QPushButton::clicked,&page,[url]{QDesktopServices::openUrl(QUrl(url));});
  };
  auto* back=button(navigationRow,QStringLiteral("←  ")+tr(L"返回游戏库"),"back");
  back->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
  QObject::connect(back,&QPushButton::clicked,&page,&QDialog::reject);
  auto* context=label(navigationRow,tr(L"游戏详情")+"  ·  "+name,"label",true);
  context->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
  auto* top=new QHBoxLayout;
  stack->addLayout(top);
  top->setSpacing(16);
  const auto& cover=Image(index,false);
  if(!cover.isNull()) {
    auto* poster=new QLabel;
    const auto scale=page.devicePixelRatioF();
    auto pixmap=QPixmap::fromImage(cover).scaled(qRound(92*scale),qRound(116*scale),Qt::KeepAspectRatio,Qt::SmoothTransformation);
    pixmap.setDevicePixelRatio(scale);
    poster->setPixmap(pixmap);
    top->addWidget(poster);
  }
  auto* heading=new QVBoxLayout;
  top->addLayout(heading,1);
  heading->addStretch();
  label(heading,name,"title",true);
  const auto english=QString::fromStdString(std::string(game.name));
  if(english!=name)label(heading,english,"sub",true);
  label(heading,QString::fromStdWString(Status(row.inspection,language)),"label",true);
  heading->addStretch();

  std::optional<VersionAction> result;
  label(stack,tr(L"运行版本"),"section");
  auto* panel=new QFrame;
  panel->setObjectName("panel");
  stack->addWidget(panel);
  auto* versions=new QVBoxLayout(panel);
  versions->setContentsMargins(16,10,16,10);
  QList<QBoxLayout*> versionRows;
  QList<QWidget*> names,commands,platforms;
  for(const auto& action:actions) {
    if(action.install)continue;
    auto* line=new QHBoxLayout;
    versions->addLayout(line);
    const auto* p=action.provider;
    versionRows.append(line);
    auto* identity=new QHBoxLayout;
    line->addLayout(identity,1);
    auto* nameBox=new QWidget;
    names.append(nameBox);
    auto* info=new QVBoxLayout(nameBox);
    info->setContentsMargins(0,0,0,0);
    info->setSpacing(2);
    info->setAlignment(Qt::AlignLeft);
    identity->addWidget(nameBox);
    if(p) {
      link(info,QString::fromStdString(p->repository),QString::fromStdWString(p->project));
      const auto& state=providers.State(*p);
      auto text=QString::fromStdString(state.version);
      if(state.Newer())text+=QStringLiteral("  →  ")+QString::fromStdString(state.latest);
      if(!text.isEmpty())label(info,text,"sub",true);
    } else label(info,"EVAC","name");
    auto* badges=new QWidget;
    platforms.append(badges);
    auto* systems=new QHBoxLayout(badges);
    systems->setContentsMargins(0,0,0,0);
    systems->setSpacing(6);
    identity->setSpacing(16);
    identity->addWidget(badges);
    const bool darkCard=qGray(palette.card)<128;
    systems->addWidget(new PlatformBadge("Windows",!p || p->builds.contains("windows-x64"),darkCard));
    systems->addWidget(new PlatformBadge("Linux",!p || p->builds.contains("linux-x64") || p->builds.contains("linux-arm64"),darkCard));
    // The registry currently has no macOS build target.
    systems->addWidget(new PlatformBadge("macOS",false,darkCard));
    identity->addStretch();
    auto* commandBox=new QWidget;
    commands.append(commandBox);
    auto* buttons=new QHBoxLayout(commandBox);
    buttons->setContentsMargins(0,0,0,0);
    line->addWidget(commandBox);
    buttons->addStretch();
    if(p && !p->builds.contains(kProviderTarget)) {
      label(buttons,QString::fromWCharArray(Translate(language,L"当前系统不支持",L"Unsupported on this system")),"unsupported");
      continue;
    }
    auto choose=[&](const VersionAction& choice,const QString& title,const char* style) {
      auto* b=button(buttons,title,style);
      b->setEnabled(!providers.install && !choice.checked);
      const auto number=int(&choice-actions.data())+1;
      b->setProperty("versionAction",number);
      if(!choice.install && number<10) {
        auto shortcut=QKeySequence(QStringLiteral("Alt+%1").arg(number));
        b->setShortcut(shortcut);
        b->setToolTip(shortcut.toString());
      }
      QObject::connect(b,&QPushButton::clicked,&page,[&,choice]{result=choice;page.accept();});
    };
    if(p)for(const auto& install:actions)if(install.provider==p && install.install){
      const auto& state=providers.State(*p);
      choose(install,providers.installing==p->id?tr(L"正在安装…"):!state.installed?tr(L"一键安装"):
             state.Newer()?tr(L"更新版本"):tr(L"安装最新版"),state.Newer() || !state.installed?"primary":"install");
    }
    choose(action,tr(action.checked?L"当前使用":L"选用"),"select");
  }
  label(stack,tr(L"模式攻略"),"section");
  auto tabs=[&](const char* id){
    auto* bar=new QTabBar;
    bar->installEventFilter(scroll);
    bar->setObjectName(id);
    bar->setDrawBase(false);
    bar->setExpanding(false);
    bar->setUsesScrollButtons(true);
    bar->setElideMode(Qt::ElideNone);
    bar->setCursor(Qt::PointingHandCursor);
    stack->addWidget(bar);
    return bar;
  };
  auto* editions=tabs("guideEditions");
  auto* modes=tabs("guideModes");
  auto* content=new QFrame;
  content->setObjectName("panel");
  stack->addWidget(content);
  auto* copy=new QVBoxLayout(content);
  copy->setContentsMargins(18,16,18,16);
  copy->setSpacing(9);
  auto* manual=label(copy,{},"manual",true);
  manual->installEventFilter(scroll);
  manual->setTextFormat(Qt::RichText);
  manual->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
  manual->setFocusPolicy(Qt::ClickFocus);
  copy->addStretch();
  for(const auto& entry:kModeGuides)if(game.id==entry.id) {
    const auto edition=QString::fromUtf8(entry.edition);
    bool exists=false;
    for(int i=0;i<editions->count();++i)if(editions->tabText(i)==edition)exists=true;
    if(!exists)editions->addTab(edition);
  }
  auto render=[&](int n){
    if(n<0)return;
    const auto& entry=kModeGuides[modes->tabData(n).toInt()];
    QString html;
    auto heading=[&](const QString& title) {
      html+=QStringLiteral("<p style='margin-top:%1px;margin-bottom:5px;font-size:%2px;color:%3'><b>%4</b></p>")
              .arg(html.isEmpty()?0:20).arg(big?22:18).arg(color(palette.text),title.toHtmlEscaped());
    };
    auto paragraph=[&](const QString& line) {
      html+=QStringLiteral("<p style='line-height:118%;margin-top:12px'>%1</p>").arg(line.toHtmlEscaped());
    };
    heading(tr(L"奖命"));
    paragraph(QString::fromUtf8(entry.lives.Get(language)));
    for(const auto& section:kGuideSections) {
      if(!section.Matches(entry))continue;
      heading(QString::fromUtf8(section.title.Get(language)));
      const auto lines=QString::fromUtf8(section.text.Get(language)).split('\n');
      bool table=false;
      int stripe=0;
      for(const auto& line:lines) {
        if(line.startsWith('^')) {
          const auto cells=line.mid(1).split('^');
          if(!table) {
            html+=QStringLiteral("<table width='100%' cellspacing='1' cellpadding='5' bgcolor='%1'>")
                    .arg(color(palette.border));
            stripe=0;
          }
          const auto bg=color(!table?palette.hover:stripe%2?palette.card:palette.background);
          html+="<tr>";
          for(const auto& cell:cells) {
            const auto value=cell.toHtmlEscaped();
            html+=QStringLiteral("<td bgcolor='%1'>%2</td>").arg(bg,table?value:"<b>"+value+"</b>");
          }
          html+="</tr>";
          table=true;
          ++stripe;
        } else {
          if(table)html+="</table>";
          table=false;
          paragraph(line);
        }
      }
      if(table)html+="</table>";
    }
    manual->setText(html);
    manual->setVisible(!html.isEmpty());
  };
  auto modeTitle=[&](std::string_view mode) {
    if(language==Language::Chinese) {
      if(mode=="Loop 1")return QStringLiteral("一周目");
      if(mode=="Loop 2")return QStringLiteral("二周目");
      if(mode=="Omote · Loop 2")return QStringLiteral("表二周");
      if(mode=="Ura · Loop 2")return QStringLiteral("里二周");
      if(mode=="1 Loop")return QStringLiteral("一周目模式");
      if(mode=="2 Loops")return QStringLiteral("二周目模式");
    }
    return QString::fromUtf8(mode.data(),qsizetype(mode.size()));
  };
  auto changeEdition=[&](int n){
    if(n<0)return;
    QSignalBlocker block(modes);
    while(modes->count())modes->removeTab(0);
    for(size_t i=0;i<std::size(kModeGuides);++i) {
      const auto& entry=kModeGuides[i];
      if(game.id==entry.id && editions->tabText(n)==QString::fromUtf8(entry.edition))
        modes->setTabData(modes->addTab(modeTitle(entry.mode)),int(i));
    }
    modes->setVisible(modes->count()>1);
    modes->setCurrentIndex(0);
    render(0);
  };
  QObject::connect(modes,&QTabBar::currentChanged,&page,render);
  QObject::connect(editions,&QTabBar::currentChanged,&page,changeEdition);
  if(!editions->count()) {
    editions->hide();
    modes->hide();
    content->hide();
    label(stack,tr(L"暂无模式资料"),"sub");
  } else {
    changeEdition(0);
    editions->setFocus();
  }
  if(editions->count())label(stack,tr(L"资料来源"),"section");
  auto* sources=new QGridLayout;
  stack->addLayout(sources);
  sources->setHorizontalSpacing(12);
  sources->setVerticalSpacing(4);
  for(int col=0;col<3;++col)sources->setColumnStretch(col,1);
  QStringList sites;
  QList<QHBoxLayout*> groups;
  for(const auto& source:kGuideSources)if(game.id==source.id) {
    const auto site=QString::fromUtf8(source.site);
    auto siteIndex=sites.indexOf(site);
    if(siteIndex<0) {
      siteIndex=groups.size();
      sites.append(site);
      auto* group=new QHBoxLayout;
      group->setSpacing(2);
      groups.append(group);
      const int cell=static_cast<int>(siteIndex);
      sources->addLayout(group,cell/3,cell%3);
    }
    auto* group=groups[siteIndex];
    const int number=group->count()+1;
    link(group,number==1?site:QStringLiteral("[%1]").arg(number),QString::fromUtf8(source.url));
  }
  for(auto* group:groups)group->addStretch();
  stack->addStretch();
  if(big) {
    auto* help=label(outer,tr(L"↑↓ 滚动　←→ 切换　X 切换焦点　A 确认　B 返回"),"label",true);
    help->setAlignment(Qt::AlignCenter);
    help->setMargin(8);
  }
  // No modal or top-level dialog. The local loop keeps the existing version
  // action alive while Qt continues to dispatch resize, scan and input events.
  QEventLoop loop;
  QObject::connect(&page,&QDialog::finished,&loop,&QEventLoop::quit);
#ifdef _WIN32
  if(!host)return {};
  page.winId();
  page.windowHandle()->setParent(host.get());
  RECT bounds{};GetClientRect(owner,&bounds);
  const auto child=reinterpret_cast<HWND>(page.winId());
  page.resize(qRound(bounds.right/page.devicePixelRatioF()),qRound(bounds.bottom/page.devicePixelRatioF()));
#else
  const auto previousTitle=parent->windowTitle();
  parent->setWindowTitle(page.windowTitle());
  page.setGeometry(parent->rect());
#endif
  page.show();
  page.raise();
#ifdef _WIN32
  SetWindowPos(child,HWND_TOP,0,0,bounds.right,bounds.bottom,SWP_NOACTIVATE);
  SetFocus(child);
#endif
  // Reserve one shared name column so the first badge starts at the same
  // left edge regardless of which actions are available on the right.
  int nameWidth=0,commandWidth=0;
  for(auto* box:names)nameWidth=std::max(nameWidth,box->sizeHint().width());
  for(auto* box:commands)commandWidth=std::max(commandWidth,box->sizeHint().width());
  int badgeWidth=0;
  for(auto* box:platforms)badgeWidth=std::max(badgeWidth,box->sizeHint().width());
  auto margins=[stack,scroll,navigationRow,versionRows,names,nameWidth,commandWidth,badgeWidth] {
    const int inset=std::max(24,(scroll->width()-1120)/2);
    const int available=scroll->width()-2*inset-32-scroll->verticalScrollBar()->sizeHint().width();
    const bool narrow=available<nameWidth+badgeWidth+commandWidth+32;
    const int center=(available-badgeWidth)/2-16;
    const int limit=available-badgeWidth-16-(narrow?0:commandWidth+16);
    const int column=std::max(nameWidth,std::min(center,limit));
    for(auto* box:names)box->setFixedWidth(column);
    for(auto* row:versionRows)
      row->setDirection(narrow?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
    stack->setContentsMargins(inset,22,inset,22);
    navigationRow->setContentsMargins(inset,10,inset,10);
  };
  margins();
  QObject::connect(page.window()->windowHandle(),&QWindow::widthChanged,&page,margins);
  if(editions->isVisibleTo(&page))editions->setFocus();
  else back->setFocus();
  scroll->verticalScrollBar()->setValue(0);
  qApp->installEventFilter(&page);
  loop.exec();
  qApp->removeEventFilter(&page);
  page.hide();
#ifdef _WIN32
  if(IsWindow(owner))SetFocus(owner);
#else
  parent->setWindowTitle(previousTitle);
  parent->setFocus();
#endif
  return result;
}
}