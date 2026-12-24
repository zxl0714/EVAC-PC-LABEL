#include "library_view.h"
#include "guide_sections.h"
#include "rankings.h"
#include "common/paths.h"
#include <QSettings>
#include <QDateTime>
#include <QLocale>
#include <QTimer>
#include <QMouseEvent>
#include <QComboBox>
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
#include <QShortcut>
#include <QScopedValueRollback>
#include <QLabel>
#include <QTabBar>
#include <QToolButton>
#include <QPainter>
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
class DetailClose final : public QPushButton {
 public:
  explicit DetailClose(const QString& label):QPushButton(label) {
    setObjectName("back");
    setToolTip(label);
    setAccessibleName(label);
    setAutoDefault(false);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(46,32);
    setAttribute(Qt::WA_Hover);
    setMouseTracking(true);
  }
  bool event(QEvent* e) override {
    switch(e->type()) {
      case QEvent::Enter:case QEvent::HoverEnter:case QEvent::MouseMove:
        if(!hovered){hovered=true;update();}
        break;
      case QEvent::Leave:case QEvent::HoverLeave:case QEvent::Hide:
        if(hovered){hovered=false;update();}
        break;
      default:break;
    }
    return QPushButton::event(e);
  }
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    const bool hot=hovered || isDown();
    if(hot)p.fillRect(rect(),QColor(210,48,55));
    else if(hasFocus())p.fillRect(rect(),palette().color(QPalette::Midlight));
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(hot?QColor(Qt::white):palette().color(QPalette::ButtonText),1.3));
    p.drawLine(18,11,28,21);
    p.drawLine(18,21,28,11);
  }
 private:
  bool hovered=false;
};

// Align the first visible letter with the EVAC label, even in a wide name column.
class ExternalLink final:public QPushButton {
 public:
  explicit ExternalLink(const QString& title):QPushButton(title) {
    setObjectName("link");
    setAutoDefault(false);
    setCursor(Qt::PointingHandCursor);
  }
  QSize sizeHint() const override {
    return {fontMetrics().horizontalAdvance(text())+2,fontMetrics().height()+8};
  }
  QSize minimumSizeHint() const override {return {22,sizeHint().height()};}
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    auto face=font();
    face.setUnderline(underMouse() || hasFocus());
    painter.setFont(face);
    const auto ink=palette().color(QPalette::ButtonText);
    painter.setPen(ink);
    const QFontMetricsF fm(face,this);
    const auto title=fm.elidedText(text(),Qt::ElideRight,width()-1);
    auto bounds=fm.tightBoundingRect(title);
    const auto x=std::max(0.0, -bounds.left());
    const auto y=height()*.5;
    painter.drawText(QPointF(x,y-bounds.center().y()),title);
  }
};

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
      outline.setJoinStyle(Qt::MiterJoin);
      painter.setPen(outline);
      painter.setBrush(Qt::NoBrush);
      bounds=logical.mapRect(QRectF(pixels).adjusted(stroke*.5,stroke*.5,-stroke*.5,-stroke*.5));
    }
    painter.drawRect(bounds);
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
  std::optional<VersionAction> choice;
  std::vector<std::function<void()>> versionRefresh;
  QWidget* library=nullptr;
  quintptr owner=0;
  bool separate=false;
  int dock=1;
  int dockWidth=0;
  int initialOverlap=0;
  bool hiddenWithOwner=false;
  std::optional<QPoint> dragOffset;
  struct Grip {
    QWidget* widget;
    Qt::Edges edges;
  };
  QList<Grip> grips;
  QRect resizeStart;
  QPoint resizeOrigin;
  void PlaceGrips() {
    const int edge=5,corner=10;
    for(const auto& grip:grips) {
      const auto edges=grip.edges;
      const bool horizontal=edges.testAnyFlags(Qt::LeftEdge|Qt::RightEdge);
      const bool vertical=edges.testAnyFlags(Qt::TopEdge|Qt::BottomEdge);
      const int n=horizontal && vertical?corner:edge;
      grip.widget->setGeometry(edges&Qt::LeftEdge?0:edges&Qt::RightEdge?width()-n:corner,
          edges&Qt::TopEdge?0:edges&Qt::BottomEdge?height()-n:corner,
          horizontal?n:width()-2*corner,vertical?n:height()-2*corner);
      grip.widget->raise();
    }
  }
  void EnableResize() {
    setMinimumSize(460,320);
    auto add=[&](Qt::Edges edges,Qt::CursorShape cursor) {
      auto* grip=new QWidget(this);
      grip->setObjectName(QStringLiteral("edge%1").arg(int(edges)));
      grip->setCursor(cursor);
      grip->setAttribute(Qt::WA_NoSystemBackground);
      grips.append({grip,edges});
    };
    add(Qt::LeftEdge,Qt::SizeHorCursor);add(Qt::RightEdge,Qt::SizeHorCursor);
    add(Qt::TopEdge,Qt::SizeVerCursor);add(Qt::BottomEdge,Qt::SizeVerCursor);
    add(Qt::LeftEdge|Qt::TopEdge,Qt::SizeFDiagCursor);
    add(Qt::RightEdge|Qt::BottomEdge,Qt::SizeFDiagCursor);
    add(Qt::RightEdge|Qt::TopEdge,Qt::SizeBDiagCursor);
    add(Qt::LeftEdge|Qt::BottomEdge,Qt::SizeBDiagCursor);
    PlaceGrips();
  }
  void resizeEvent(QResizeEvent* event) override {
    QDialog::resizeEvent(event);
    PlaceGrips();
  }
  bool ResizeFrom(Qt::Edges edges,QMouseEvent* event) {
    if(event->type()==QEvent::MouseButtonPress && event->button()==Qt::LeftButton) {
      resizeStart=geometry();
      resizeOrigin=event->globalPosition().toPoint();
      return true;
    }
    if(!resizeStart.isValid())return false;
    if(event->type()==QEvent::MouseButtonRelease) {
      resizeStart={};
      return true;
    }
    if(event->type()!=QEvent::MouseMove || !(event->buttons()&Qt::LeftButton))return false;
    auto r=resizeStart;
    const QPoint delta=event->globalPosition().toPoint()-resizeOrigin;
    if(edges&Qt::LeftEdge)r.setLeft(std::min(r.left()+delta.x(),r.right()+1-minimumWidth()));
    if(edges&Qt::RightEdge)r.setWidth(std::max(minimumWidth(),r.width()+delta.x()));
    if(edges&Qt::TopEdge)r.setTop(std::min(r.top()+delta.y(),r.bottom()+1-minimumHeight()));
    if(edges&Qt::BottomEdge)r.setHeight(std::max(minimumHeight(),r.height()+delta.y()));
    if(r==geometry())return true;
    // The outside edge can change width without breaking the shared seam.
    if(!((dock==1 && edges==Qt::RightEdge) || (dock==-1 && edges==Qt::LeftEdge)))dock=0;
    setGeometry(r);
    dockWidth=width();
#ifdef _WIN32
    RECT bounds{};
    if(GetWindowRect(reinterpret_cast<HWND>(winId()),&bounds))dockWidth=bounds.right-bounds.left;
#endif
    if(dock)Align();
    return true;
  }
  void Remember() {
    renderer.pane={saveGeometry(),dock,dockWidth,initialOverlap};
  }
  void Restore() {
    const auto& saved=renderer.pane;
    if(!saved.geometry.isEmpty() && restoreGeometry(saved.geometry)) {
      dock=saved.dock;
      dockWidth=saved.width;
      initialOverlap=saved.overlap;
      if(!dock)return;
    }
    Align();
    // The saved dock may have been on a monitor that was disconnected.
#ifdef _WIN32
    RECT r{};
    GetWindowRect(reinterpret_cast<HWND>(winId()),&r);
    const RECT title{r.left,r.top,r.right,r.top+24};
    const bool visible=MonitorFromRect(&title,MONITOR_DEFAULTTONULL)!=nullptr;
#else
    const bool visible=QGuiApplication::screenAt(frameGeometry().topLeft()+QPoint(12,12))!=nullptr;
#endif
    if(!visible){dock=1;dockWidth=0;Align();}
  }
  void Align(bool snapping=false) {
    if(!separate || (!dock && !snapping))return;
    QRect anchor,work,current;
    int gap=16,minWidth=470;
#ifdef _WIN32
    const auto window=reinterpret_cast<HWND>(owner);
    if(!IsWindow(window))return;
    if(IsIconic(window)) {
      if(isVisible()){hiddenWithOwner=true;hide();}
      return;
    }
    if(hiddenWithOwner){hiddenWithOwner=false;show();}
    RECT bounds{},pos{};
    MONITORINFO mi{sizeof(mi)};
    if(!GetWindowRect(window,&bounds) || !GetWindowRect(reinterpret_cast<HWND>(winId()),&pos) ||
       !GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi))return;
    // The launcher's custom frame occupies the entire Win32 window rectangle.
    const bool maximized=IsZoomed(window);
    auto rectOf=[](const RECT& r){return QRect(r.left,r.top,r.right-r.left,r.bottom-r.top);};
    anchor=rectOf(bounds);
    work=rectOf(mi.rcWork);
    current=rectOf(pos);
    gap=MulDiv(gap,GetDpiForWindow(window),96);
    minWidth=MulDiv(minWidth,GetDpiForWindow(window),96);
#else
    if(!library || library->isMinimized())return;
    const bool maximized=library->isMaximized();
    anchor=library->frameGeometry();
    work=library->screen()->availableGeometry();
    current=frameGeometry();
#endif
    if(maximized)anchor=anchor.intersected(work);
    const int right=work.right()-anchor.right(),left=anchor.left()-work.left();
    const int w=std::min(work.width(),std::max(minWidth,anchor.width()));
    const int h=anchor.height();
    if(snapping) {
      if(current.bottom()<anchor.top() || current.top()>anchor.bottom())return;
      if(std::abs(current.left()-anchor.right()-1)<=gap)dock=1;
      else if(std::abs(current.right()-anchor.left()+1)<=gap)dock=-1;
      else return;
      initialOverlap=0;
    }
    // Choose a width and edge only when attaching. Crossing a work-area
    // boundary while dragging the library must not squeeze or flip the pane.
    if(!dockWidth) {
      if(right<minWidth && left>=minWidth)dock=-1;
      const int space=dock>0?right:left;
      dockWidth=space>=minWidth?std::min(space,w):std::min(w,std::max(minWidth,work.width()/2));
      initialOverlap=maximized?0:std::clamp(dockWidth-space,0,dockWidth);
    }
    const int width=maximized?std::min(dockWidth,std::max(minWidth,work.width()/2)):dockWidth;
    const int overlap=maximized?width:initialOverlap;
    const int x=dock>0?anchor.right()+1-overlap:anchor.left()-width+overlap;
    const int y=anchor.top();
    const bool sameSize=current.size()==QSize(width,h);
    if(sameSize && current.topLeft()==QPoint(x,y))return;
#ifdef _WIN32
    const auto pane=reinterpret_cast<HWND>(winId());
    SetWindowPos(pane,nullptr,x,y,width,h,SWP_NOZORDER|SWP_NOACTIVATE|(sameSize?SWP_NOSIZE:0));
    // Qt handles WM_DPICHANGED synchronously and can apply a suggested
    // logical size even on a move-only SetWindowPos. Preserve the new font
    // scale but restore the pair's physical edges after that transition.
    RECT actual{};
    if(GetWindowRect(pane,&actual) && rectOf(actual)!=QRect(x,y,width,h))
      SetWindowPos(pane,nullptr,x,y,width,h,SWP_NOZORDER|SWP_NOACTIVATE);
#else
    if(sameSize)move(x,y);
    else setGeometry(x,y,width,h);
#endif
  }
  void Navigate(MenuKey key) {
    auto* current=focusWidget();
    auto* area=ScrollFor(current);
    if(key==MenuKey::Back){reject();return;}
    if(key==MenuKey::Up || key==MenuKey::Down) {
      auto* bar=ReaderFor(current)->verticalScrollBar();
      bar->setValue(bar->value()+(key==MenuKey::Down?1:-1)*std::max(48,bar->pageStep()/6));
      return;
    }
    if(key==MenuKey::Confirm) {
      if(auto* b=qobject_cast<QPushButton*>(current))b->click();
      else if(auto* list=qobject_cast<QComboBox*>(current))list->showPopup();
      return;
    }
    if(key==MenuKey::Left || key==MenuKey::Right) {
      if(auto* list=qobject_cast<QComboBox*>(current);list && list->count()>0) {
        const int n=(list->currentIndex()+(key==MenuKey::Right?1:-1)+list->count())%list->count();
        list->setCurrentIndex(n);
        list->activated(n);
        return;
      }
      if(auto* tabs=qobject_cast<QTabBar*>(current);tabs && tabs->count()) {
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
           (qobject_cast<QPushButton*>(next)||qobject_cast<QTabBar*>(next)||qobject_cast<QComboBox*>(next))) {
          next->setFocus(Qt::TabFocusReason);
          if(auto* target=ScrollFor(next);target->isAncestorOf(next))target->ensureWidgetVisible(next);
          break;
        }
      }
    }
  }
 private:
  QScrollArea* ScrollFor(QWidget* widget) {
    for(auto* w=widget;w && w!=this;w=w->parentWidget())
      if(auto* area=qobject_cast<QScrollArea*>(w))return area;
    return findChild<QScrollArea*>("detailsScroll");
  }
  QScrollArea* ReaderFor(QWidget* widget) {
    auto* area=ScrollFor(widget);
    auto* doc=findChild<QScrollArea*>("guideScroll");
    if(doc && doc->isVisible() && area->objectName()=="detailsScroll") {
      if(area->verticalScrollBar()->maximum()>0)area->ensureWidgetVisible(doc,0,0);
      return doc;
    }
    return area;
  }
  LibraryRenderer& renderer;
  bool eventFilter(QObject* object,QEvent* event) override {
    if(parentWidget() && object==parentWidget() && event->type()==QEvent::Resize)
      setGeometry(parentWidget()->rect());
    if(separate && isVisible() && event->type()>=QEvent::MouseButtonPress && event->type()<=QEvent::MouseMove) {
      for(const auto& grip:grips)if(object==grip.widget)
        return ResizeFrom(grip.edges,static_cast<QMouseEvent*>(event));
    }
    if(separate && isVisible() && event->type()>=QEvent::MouseButtonPress && event->type()<=QEvent::MouseMove &&
       object && object->objectName()=="navigation" &&
       isAncestorOf(qobject_cast<QWidget*>(object))) {
      if(event->type()==QEvent::MouseButtonPress) {
        auto* mouse=static_cast<QMouseEvent*>(event);
        if(mouse->button()==Qt::LeftButton) {
          dragOffset=mouse->globalPosition().toPoint()-frameGeometry().topLeft();
          return true;
        }
      } else if(event->type()==QEvent::MouseMove && dragOffset) {
        dock=0;
        move(static_cast<QMouseEvent*>(event)->globalPosition().toPoint()-*dragOffset);
        return true;
      } else if(event->type()==QEvent::MouseButtonRelease && dragOffset) {
        dragOffset.reset();
        Align(true);
        return true;
      } else if(event->type()==QEvent::MouseButtonDblClick) {
        dock=1;
        dockWidth=0;
        dragOffset.reset();
        Align();
        return true;
      }
    }
    if(event->type()==QEvent::KeyPress && (renderer.pageView==this || renderer.sideView==this) &&
       (object==this || object==parentWidget() || isAncestorOf(qobject_cast<QWidget*>(object)))) {
      if(QApplication::activePopupWidget())return false;
      auto* input=static_cast<QKeyEvent*>(event);
      if(input->matches(QKeySequence::Copy) && renderer.CopyGuideSelection())return true;
      switch(input->key()) {
        case Qt::Key_Escape:reject();return true;
        case Qt::Key_Tab:Navigate(MenuKey::Details);return true;
        case Qt::Key_F1:if(!input->isAutoRepeat())Navigate(MenuKey::Details);return true;
        case Qt::Key_Up:Navigate(MenuKey::Up);return true;
        case Qt::Key_Down:Navigate(MenuKey::Down);return true;
        case Qt::Key_PageUp:case Qt::Key_PageDown:{
          auto* bar=ReaderFor(focusWidget())->verticalScrollBar();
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
  void wheelEvent(QWheelEvent* event) override {
    QScrollArea::wheelEvent(event);
    if(objectName()=="guideScroll")event->accept();
  }
 public:
  void StyleArrows() {
    for(auto* bar:findChildren<QTabBar*>())
      for(auto* button:bar->findChildren<QToolButton*>()) {
        button->installEventFilter(this);
        button->setCursor(Qt::PointingHandCursor);
        button->setAttribute(Qt::WA_Hover);
      }
  }
 private:
  bool eventFilter(QObject* watched,QEvent* event) override {
    if(auto* b=qobject_cast<QToolButton*>(watched);b && event->type()==QEvent::Paint) {
      QPainter painter(b);
      painter.setRenderHint(QPainter::Antialiasing);
      const auto foreground=b->palette().color(QPalette::ButtonText);
      painter.fillRect(b->rect(),b->palette().color(QPalette::Button));
      auto ink=foreground;
      if(!b->isEnabled())ink.setAlpha(85);
      else if(b->underMouse()) {
        auto tint=ink;
        tint.setAlpha(b->isDown()?45:22);
        painter.fillRect(b->rect(),tint);
      }
      painter.setPen(QPen(ink,1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
      painter.translate(b->width()/2.,b->height()/2.);
      if(b->arrowType()==Qt::LeftArrow)painter.scale(-1,1);
      painter.drawPolyline(QPolygonF{{-2,-5},{3,0},{-2,5}});
      return true;
    }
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
  auto* current=sideView && sideView->isActiveWindow()?sideView.data():pageView;
  auto* manual=current?current->findChild<QLabel*>("manual"):nullptr;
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
namespace {
std::unique_ptr<QSettings> WindowSettings(const fs::path& root) {
  if(root.empty())return {};
  try {
    auto path=DataChild(root,"user-data/windows.ini");
    if(path!=root/"user-data"/"windows.ini")return {};
    auto settings=std::make_unique<QSettings>(QString::fromStdString(Utf8(path)),QSettings::IniFormat);
#ifdef _WIN32
    settings->beginGroup("windows");
#else
    settings->beginGroup("linux");
#endif
    return settings;
  } catch(const std::exception&) {return {};}
}
}
QRect LibraryRenderer::LoadLayout(const fs::path& root,QWidget* library) {
  auto settings=WindowSettings(root);
  if(!settings)return {};
  if(library)library->restoreGeometry(settings->value("library").toByteArray());
  restoreMaximized=settings->value("maximized",false).toBool();
  reopenSide=settings->value("open",false).toBool();
  pane.geometry=settings->value("details").toByteArray();
  pane.dock=std::clamp(settings->value("dock",1).toInt(),-1,1);
  pane.width=std::clamp(settings->value("width").toInt(),0,32768);
  pane.overlap=std::clamp(settings->value("overlap").toInt(),0,pane.width);
  return settings->value("bounds").toRect();
}
void LibraryRenderer::SaveLayout(const fs::path& root,QRect bounds,bool maximized,QWidget* library) {
  if(auto* view=dynamic_cast<DetailView*>(sideView.data()))view->Remember();
  reopenSide=bool(sideView);
  auto settings=WindowSettings(root);
  if(!settings)return;
  if(library)settings->setValue("library",library->saveGeometry());
  if(bounds.isValid())settings->setValue("bounds",bounds);
  settings->setValue("maximized",maximized);
  settings->setValue("open",reopenSide);
  settings->setValue("details",pane.geometry);
  settings->setValue("dock",pane.dock);
  settings->setValue("width",pane.width);
  settings->setValue("overlap",pane.overlap);
}
void LibraryRenderer::AlignSide() {
  if(auto* view=dynamic_cast<DetailView*>(sideView.data()))view->Align();
}
void LibraryRenderer::RefreshVersions() {
  for(auto* dialog:{pageView,sideView.data()})
    if(auto* view=dynamic_cast<DetailView*>(dialog))
      for(const auto& refresh:view->versionRefresh)refresh();
}
void LibraryRenderer::UpdateSideStatus(const Inspection& inspection) {
  if(!sideView)return;
  auto* summary=sideView->findChild<QWidget*>("gameSummary");
  if(auto* status=summary?summary->findChild<QLabel*>("label"):nullptr)
    status->setText(QString::fromStdWString(Status(inspection,language)));
}
void LibraryRenderer::CloseSide() {
  if(sideView)sideView->reject();
}
std::optional<VersionAction> LibraryRenderer::GamePage(QWidget* parent,quintptr nativeOwner,size_t index,const Row& row,bool eandis,bool big,const fs::path& root,
    std::function<void(VersionAction)> detachedAction,ExternalControl entry) {
  const bool detached=bool(detachedAction);
  if(pageView)return {};
  const auto& game=LauncherCatalogue()[index];
  const auto actions=VersionActions(game,row,eandis);
  const auto& palette=big?kDarkDesktop:Colors();
  const auto tr=[&](const wchar_t* key){return QString::fromWCharArray(T(key));};
  const auto name=QString::fromStdString(std::string(game.DisplayName()));
  const auto color=[](QRgb rgb){return QColor::fromRgb(rgb).name();};
#ifdef _WIN32
  const auto owner=reinterpret_cast<HWND>(nativeOwner);
  std::unique_ptr<QWindow> host(detached?nullptr:QWindow::fromWinId(WId(nativeOwner)));
#else
  (void)nativeOwner;
#endif
  std::shared_ptr<QSettings> memory;
  if(!root.empty())try {
    auto file=DataChild(root,"user-data/details.ini");
    if(file==root/"user-data"/"details.ini") {
      memory=std::make_shared<QSettings>(QString::fromStdString(Utf8(file)),QSettings::IniFormat);
      memory->beginGroup(QString::fromStdString(std::string(game.id)));
    }
  } catch(const std::exception&) {} // A read-only profile must still open.
  auto instance=std::make_unique<DetailView>(detached?nullptr:parent,*this);
  auto& page=*instance;
  page.separate=detached;
  page.owner=nativeOwner;
  page.library=parent;
  page.setProperty("gameIndex",int(index));
  QScopedValueRollback<QDialog*> active(pageView,detached?nullptr:&page);
  const auto pageFont=LauncherFont(language);
  page.setFont(pageFont);
  page.setWindowTitle(tr(L"游戏详情")+" · "+name);
  page.setObjectName("gamePage");
  page.setStyleSheet(QStringLiteral(R"(
    QDialog, QScrollArea, QWidget#body {background:%1; border:0}
    QLabel, QPushButton, QTabBar, QComboBox {color:%2; font-size:14px}
    QLabel#title {font-size:22px; font-weight:600}
    QLabel#label {font-size:13px; font-weight:600; color:%3}
    QLabel#sub, QLabel#unsupported {font-size:12px; color:%4}
    QLabel#manual {font-size:16px; padding-bottom:8px}
    QLabel#section {font-size:18px; font-weight:700; color:%2}
    QLabel#platform {font-size:12px; font-weight:600}
    QFrame#navigation {background:%5; border-bottom:1px solid %6}
    QFrame#panel {background:%5; border:1px solid %6;}
    QTabBar {background:transparent; border:none}
    QTabBar::scroller {width:48px}
    QTabBar QToolButton {background:%1;color:%3;border:0}
    QFrame#panel QTabBar QToolButton {background:%5;color:%3}
    QTabBar::tab {padding:8px 15px; color:%4; border-bottom:3px solid transparent}
    QTabBar::tab:hover:!selected {background:%7; color:%3}
    QTabBar::tab:selected {border-bottom:3px solid %3; color:%3; font-weight:600}
    QTabBar#guideEditions::tab:selected:focus {background:%7}
    QTabBar#boardDifficulty::tab, QTabBar#boardShips::tab, QTabBar#guideModes::tab {border:0; margin-right:6px; background:%5; padding:7px 14px}
    QTabBar#boardDifficulty::tab:selected, QTabBar#boardShips::tab:selected, QTabBar#guideModes::tab:selected, QPushButton#primary {background:%8; color:%9}
    QTabBar#boardDifficulty::tab:hover:!selected, QTabBar#boardShips::tab:hover:!selected, QTabBar#guideModes::tab:hover:!selected {background:%7}
    QPushButton {border:1px solid %6; background:%5; padding:7px 12px;}
    QLabel#versionDates {font-size:12px; color:%4}
    QLabel#versionError {font-size:13px; color:%10}
    QPushButton#select, QPushButton#install {padding:7px 6px}
    QPushButton#install:enabled {background:%8; color:%9}
    QPushButton:focus {border:1px solid %3}
    QPushButton:disabled {color:%4; background:%1}
    QPushButton#link {color:%3; border:0; padding:4px; background:transparent}
    QPushButton#link:hover {text-decoration:underline}
    QComboBox {padding:6px 24px 6px 10px;border:1px solid %6;background:%5}
    QComboBox::drop-down {border:0;width:24px}
    QComboBox::down-arrow {image:none;width:0;height:0}
    QComboBox QAbstractItemView {color:%2;background:%5;selection-color:%9;selection-background-color:%8}
    QTabBar#openRankings::tab {font-size:17px;font-weight:600;padding:8px 12px}
    QTabBar#openRankings::tab:selected:focus {background:%7}
    QPushButton#downloadReplay {color:%3;border:none;background:transparent;padding:3px 0;text-align:left}
    QPushButton#downloadReplay:hover, QPushButton#downloadReplay:focus {text-decoration:underline}
    QPushButton#downloadReplay:disabled {color:%4}
  )").arg(color(palette.background),color(palette.text),color(palette.accent),color(palette.muted_text),
          color(palette.card),color(palette.border),color(palette.hover),color(palette.action),color(palette.action_text)).arg(qGray(palette.card)<128?"#ff9999":"#a62d30"));
  if(big)page.setStyleSheet(page.styleSheet()+QStringLiteral(R"(
    QLabel, QPushButton, QTabBar, QComboBox {font-size:18px}
    QLabel#title {font-size:28px}
    QLabel#label, QLabel#sub, QLabel#unsupported, QLabel#versionDates, QLabel#versionError {font-size:16px}
    QLabel#manual {font-size:20px}
    QLabel#section {font-size:22px}
    QLabel#platform {font-size:15px}
    QPushButton:focus {background:%1;color:%2}
    QTabBar::tab:selected:focus, QTabBar#boardShips::tab:selected:focus {background:%1;color:%2}
    QScrollArea#rankingScroll QPushButton {padding:6px 8px}
    QScrollArea#rankingScroll QPushButton#downloadReplay {background:transparent;border:none;padding:3px 0;color:%3}
    QScrollArea#rankingScroll QTabBar::tab {padding:7px 9px}
  )").arg(color(palette.action),color(palette.action_text),color(palette.accent)));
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
  auto* columns=new QHBoxLayout;
  columns->setSpacing(0);
  outer->addLayout(columns,1);
  scroll->setObjectName("detailsScroll");
  columns->addWidget(scroll,55);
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
  auto link=[&](QBoxLayout* box,const QString& title,const QString& url){
    auto* b=new ExternalLink(title);
    box->addWidget(b);
    b->setToolTip(url);
    QObject::connect(b,&QPushButton::clicked,&page,[url]{QDesktopServices::openUrl(QUrl(url));});
  };
  auto* back=detached?new DetailClose(tr(L"关闭")):
                      button(navigationRow,QStringLiteral("←  ")+tr(L"返回游戏库"),"back");
  back->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
  QObject::connect(back,&QPushButton::clicked,&page,&QDialog::reject);
  if(detached) {
    navigation->setCursor(Qt::SizeAllCursor);
    navigation->setFixedHeight(32);
    navigation->setStyleSheet(QStringLiteral("QFrame#navigation {background:%1; border:none}")
                              .arg(color(palette.background)));
    navigationRow->addStretch();
    navigationRow->addWidget(back);
  } else {
    auto* context=label(navigationRow,tr(L"游戏详情")+"  ·  "+name,"label",true);
    context->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
  }
  auto* summary=new QWidget;
  summary->setObjectName("gameSummary");
  summary->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
  auto* top=new QHBoxLayout(summary);
  top->setContentsMargins(0,0,0,0);
  stack->addWidget(summary);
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

  auto* versionTitle=label(stack,tr(L"运行版本"),"section");
  auto* fold=button(stack,{},"foldVersions");
  fold->setCheckable(true);
  fold->setChecked(entry==ExternalControl::Version);
  fold->hide();
  fold->setStyleSheet(QStringLiteral("QPushButton#foldVersions {background:transparent; border:0; padding:2px 0; text-align:left; font-size:16px; font-weight:600; color:%1} QPushButton#foldVersions:hover {color:%2}")
                      .arg(color(palette.text),color(palette.muted_text)));
  auto* panel=new QFrame;
  panel->setObjectName("panel");
  stack->addWidget(panel);
  auto* versions=new QVBoxLayout(panel);
  versions->setContentsMargins(16,10,16,10);
  QList<QBoxLayout*> versionRows;
  QList<QWidget*> names,platforms;
  const auto dateText=[lang=language](const QDate& date) {
    if(!date.isValid())return QStringLiteral("—");
    if(lang==Language::English)return QLocale(QLocale::English,QLocale::UnitedStates).toString(date,"MMM d, yyyy");
    if(lang==Language::Korean)return date.toString(QStringLiteral("yyyy년 M월 d일"));
    return date.toString(QStringLiteral("yyyy年M月d日"));
  };
  auto actionFont=page.font();
  actionFont.setPixelSize(big?18:14);
  const QFontMetrics metrics(actionFont);
  const int selectWidth=std::max({big?94:72,metrics.horizontalAdvance(tr(L"使用中"))+18,
                                  metrics.horizontalAdvance(tr(L"选用"))+18});
  int installWidth=selectWidth;
  for(auto key:{L"安装",L"已安装",L"更新"})
    installWidth=std::max(installWidth,metrics.horizontalAdvance(tr(key))+18);
  // Keep the same column grid across games, even with only the built-in
  // version or with no compatible package on this platform.
  int nameWidth=metrics.horizontalAdvance("EVAC");
  for(const auto& entry:LauncherCatalogue())
    for(const auto* provider:RegisteredProviders(entry.id))
      nameWidth=std::max(nameWidth,metrics.horizontalAdvance(QString::fromStdString(provider->repository))+2);
  nameWidth=std::min(nameWidth,16*actionFont.pixelSize());
  const int compactNameWidth=14*actionFont.pixelSize();
  auto dateFont=actionFont;
  dateFont.setPixelSize(big?16:12);
  const QFontMetrics dateMetrics(dateFont);
  const auto sample="  "+dateText(QDate(2026,12,28));
  const int dateWidth=std::max(dateMetrics.horizontalAdvance(tr(L"上次检查")+sample),
                               dateMetrics.horizontalAdvance(tr(L"最后更新")+sample))+6;
  const int commandWidth=dateWidth+12+installWidth+6+selectWidth;
  QList<QBoxLayout*> metadataRows;
  for(const auto& action:actions) {
    if(action.install)continue;
    auto* line=new QHBoxLayout;
    line->setSpacing(12);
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
    info->setAlignment(Qt::AlignVCenter);
    identity->addWidget(nameBox);
    QLabel* version=nullptr;
    if(p) {
      link(info,QString::fromStdString(p->repository),QString::fromStdWString(p->project));
      if(!p->saveFormat.empty() || !p->replayFormat.empty()) {
        auto* project=info->itemAt(0)->widget();
        project->setToolTip(project->toolTip()+"\nSave: "+QString::fromStdString(p->saveFormat.empty()?"—":p->saveFormat)+
                            "\nReplay: "+QString::fromStdString(p->replayFormat.empty()?"—":p->replayFormat));
      }
      version=label(info,{},"sub",true);
      version->hide();
    } else label(info,"EVAC","name");
    auto* badges=new QWidget;
    platforms.append(badges);
    auto* systems=new QHBoxLayout(badges);
    systems->setContentsMargins(0,0,0,0);
    systems->setSpacing(6);
    identity->setSpacing(12);
    identity->addWidget(badges);
    const bool darkCard=qGray(palette.card)<128;
    systems->addWidget(new PlatformBadge("Windows",!p || p->builds.contains("windows-x64"),darkCard));
    systems->addWidget(new PlatformBadge("Linux",!p || p->builds.contains("linux-x64") || p->builds.contains("linux-arm64"),darkCard));
    systems->addWidget(new PlatformBadge("macOS",false,darkCard));
    identity->addStretch();
    auto* commandBox=new QWidget;
    line->addWidget(commandBox);
    auto* meta=new QHBoxLayout(commandBox);
    meta->setContentsMargins(0,0,0,0);
    meta->setSpacing(12);
    if(p && !p->builds.contains(kProviderTarget)) {
      meta->addStretch();
      label(meta,tr(L"当前系统不支持"),"unsupported");
      continue;
    }
    QLabel* dates=nullptr;
    QLabel* error=nullptr;
    if(p) {
      metadataRows.append(meta);
      dates=label(meta,{},"versionDates");
      dates->setProperty("provider",QString::fromStdString(p->id));
      dates->setToolTip(tr(L"最新版本的发布日期"));
      dates->setMinimumWidth(dateWidth);
      error=label(versions,{},"versionError",true);
      error->setAlignment(Qt::AlignRight);
      error->setTextInteractionFlags(Qt::TextSelectableByMouse);
      error->hide();
    }
    auto* buttons=new QHBoxLayout;
    buttons->setSpacing(6);
    meta->addLayout(buttons);
    buttons->addStretch();
    auto choose=[&](const VersionAction& choice,const QString& title,const char* style) {
      auto* b=button(buttons,title,style);
      b->setFixedWidth(choice.install?installWidth:selectWidth);
      const auto number=int(&choice-actions.data())+1;
      b->setProperty("versionAction",number);
      if(!choice.install && number<10) {
        auto shortcut=QKeySequence(QStringLiteral("Alt+%1").arg(number));
        auto* key=new QShortcut(shortcut,&page);
        QObject::connect(key,&QShortcut::activated,b,&QPushButton::click);
        b->setToolTip(shortcut.toString());
      }
      QObject::connect(b,&QPushButton::clicked,&page,[this,&page,choice,index,fold]{
        if(choice.install && installVersion) {
          fold->setChecked(true);
          installVersion(index,*choice.provider);
        }
        else {page.choice=choice;page.accept();}
      });
      return b;
    };
    QPushButton* installButton=nullptr;
    if(p)for(const auto& install:actions)if(install.provider==p && install.install)
      installButton=choose(install,tr(L"安装"),"install");
    auto* selectButton=choose(action,tr(action.checked?L"使用中":L"选用"),"select");
    auto refresh=[=,this] {
      selectButton->setEnabled(!providers.install && !action.checked);
      if(!p || !installButton)return;
      const auto& state=providers.State(*p);
      const bool installing=providers.installing==p->id;
      const bool reading=providers.local.contains(p->id) && !providers.states.contains(p->id);
      const bool newer=state.Newer();
      installButton->setText(installing || reading?QStringLiteral("…"):
          tr(!state.installed?L"安装":newer?L"更新":L"已安装"));
      installButton->setEnabled(!providers.install && !reading && (!state.installed || newer));
      const auto checked=state.checked>0?QDateTime::fromSecsSinceEpoch(state.checked).date():QDate{};
      const auto published=QDateTime::fromString(QString::fromStdString(state.publishedAt),Qt::ISODate).toLocalTime().date();
      dates->setText(tr(L"上次检查")+"  "+dateText(checked)+"\n"+tr(L"最后更新")+"  "+dateText(published));
      auto text=QString::fromStdString(state.version);
      if(newer)text+=QStringLiteral("  →  ")+QString::fromStdString(state.latest);
      version->setText(text);
      version->setVisible(!text.isEmpty());
      QString reason=QString::fromStdString(state.error).simplified();
      if(!reason.isEmpty()) {
        if(reason=="No compatible package for this platform")reason=tr(L"没有适用于当前系统的安装包");
        else if(reason=="Provider package SHA-256 mismatch")reason=tr(L"下载文件校验失败");
        else if(reason.startsWith("GitHub request failed") || reason.contains("resolve host",Qt::CaseInsensitive))
          reason=tr(L"网络连接失败")+" ("+reason+")";
        reason=tr(!state.installFailed?L"检查失败":state.installed?L"更新失败":L"安装失败")+" · "+reason;
      } else if(state.installed && state.version.empty() && !installing)
        reason=tr(L"无法识别本地版本，无法比较更新。");
      if(error->text()!=reason) {
        error->setText(reason);
        error->setVisible(!reason.isEmpty());
        if(!reason.isEmpty())QTimer::singleShot(20000,error,[error,reason]{
          if(error->text()==reason)error->hide();
        });
      }
    };
    refresh();
    page.versionRefresh.push_back(refresh);
  }
  auto* guide=new QWidget;
  auto* side=big?new GuideScrollArea:nullptr;
  QVBoxLayout* sidebar=nullptr;
  if(side) {
    side->setObjectName("rankingScroll");
    side->verticalScrollBar()->setStyleSheet(ScrollBarStyle(palette));
    side->setWidgetResizable(true);
    auto* right=new QWidget;
    right->setObjectName("body");
    side->setWidget(right);
    sidebar=new QVBoxLayout(right);
    sidebar->setContentsMargins(4,22,24,22);
    sidebar->setSpacing(14);
    columns->addWidget(side,45);
  }
  AddRankings(stack,guide,root,game.id,language,memory.get(),side?side:scroll,sidebar,ActiveProvider(game,row,eandis));
  if(side && !sidebar->count())side->hide();
  stack->addWidget(guide,1);
  auto* document=new GuideScrollArea;
  document->setObjectName("guideScroll");
  document->verticalScrollBar()->setStyleSheet(ScrollBarStyle(palette));
  document->setWidgetResizable(true);
  document->setMinimumHeight(big?240:170);
  document->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
  auto* paper=new QWidget;
  paper->setObjectName("body");
  document->setWidget(paper);
  auto* article=new QVBoxLayout(paper);
  article->setContentsMargins(0,0,0,0);
  article->setSpacing(12);
  auto* tips=new QVBoxLayout(guide);
  tips->setContentsMargins(0,0,0,0);
  tips->setSpacing(14);
  auto tabs=[&](const char* id){
    auto* bar=new QTabBar;
    bar->installEventFilter(document);
    bar->setObjectName(id);
    bar->setDrawBase(false);
    bar->setExpanding(false);
    bar->setUsesScrollButtons(true);
    bar->setElideMode(Qt::ElideNone);
    bar->setCursor(Qt::PointingHandCursor);
    tips->addWidget(bar);
    return bar;
  };
  auto* editions=tabs("guideEditions");
  auto* modes=tabs("guideModes");
  auto* content=new QFrame;
  content->setObjectName("panel");
  tips->addWidget(document,1);
  article->addWidget(content);
  auto* copy=new QVBoxLayout(content);
  copy->setContentsMargins(18,16,18,16);
  copy->setSpacing(9);
  auto* manual=label(copy,{},"manual",true);
  manual->installEventFilter(document);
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
  const auto* localTips=nativeRegistry.Find(game.id);
  if(localTips)for(const auto& tip:localTips->tips) {
    auto title=QString::fromStdString(tip.edition);
    bool exists=false;
    for(int i=0;i<editions->count();++i)if(editions->tabText(i)==title)exists=true;
    if(!exists)editions->addTab(title);
  }
  auto render=[=,this](int n){
    if(n<0)return;
    if(localTips) {
      const auto& tip=localTips->tips.at(modes->tabData(n).toInt());
      const auto it=tip.text.find(std::string(LanguageCode(language)));
      const auto& body=it!=tip.text.end() && !it->second.empty()?it->second:tip.text.at("en");
      if(memory) {
        auto key=QString::fromStdString(tip.edition);
        memory->setValue("edition",key);
        memory->setValue("mode/"+key,QString::fromStdString(tip.mode));
      }
      manual->setTextFormat(Qt::PlainText);
      manual->setText(QString::fromStdString(body));
      document->verticalScrollBar()->setValue(0);
      return;
    }
    const auto& entry=kModeGuides[modes->tabData(n).toInt()];
    if(memory) {
      const auto key=QString::fromUtf8(entry.edition);
      memory->setValue("edition",key);
      memory->setValue("mode/"+key,QString::fromUtf8(entry.mode));
    }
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
    document->verticalScrollBar()->setValue(0);
    manual->setText(html);
    manual->setVisible(!html.isEmpty());
  };
  auto modeTitle=[this](std::string_view mode) {
    if(language==Language::Chinese) {
      if(mode=="Loop 1")return QStringLiteral("一周目");
      if(mode=="Loop 2")return QStringLiteral("二周目");
      if(mode=="Omote · Loop 2")return QStringLiteral("表二周");
      if(mode=="Ura · Loop 2")return QStringLiteral("里二周");
      if(mode=="1 Loop")return QStringLiteral("一周目模式");
      if(mode=="2 Loops")return QStringLiteral("二周目模式");
    } else if(language==Language::Japanese) {
      if(mode=="Loop 1")return QStringLiteral("1周目");
      if(mode=="Loop 2")return QStringLiteral("2周目");
      if(mode=="Omote · Loop 2")return QStringLiteral("表2周目");
      if(mode=="Ura · Loop 2")return QStringLiteral("裏2周目");
      if(mode=="1 Loop")return QStringLiteral("1周モード");
      if(mode=="2 Loops")return QStringLiteral("2周モード");
    } else if(language==Language::Korean) {
      if(mode=="Loop 1")return QStringLiteral("1주차");
      if(mode=="Loop 2")return QStringLiteral("2주차");
      if(mode=="Omote · Loop 2")return QStringLiteral("표 2주차");
      if(mode=="Ura · Loop 2")return QStringLiteral("이면 2주차");
      if(mode=="1 Loop")return QStringLiteral("1주 모드");
      if(mode=="2 Loops")return QStringLiteral("2주 모드");
    }
    return QString::fromUtf8(mode.data(),qsizetype(mode.size()));
  };
  auto changeEdition=[=,id=std::string(game.id)](int n){
    if(n<0)return;
    QSignalBlocker block(modes);
    while(modes->count())modes->removeTab(0);
    for(size_t i=0;i<std::size(kModeGuides);++i) {
      const auto& entry=kModeGuides[i];
      if(id==entry.id && editions->tabText(n)==QString::fromUtf8(entry.edition))
        modes->setTabData(modes->addTab(modeTitle(entry.mode)),int(i));
    }
    modes->setVisible(modes->count()>1);
    if(localTips)for(size_t i=0;i<localTips->tips.size();++i) {
      const auto& tip=localTips->tips[i];
      if(editions->tabText(n)==QString::fromStdString(tip.edition))
        modes->setTabData(modes->addTab(QString::fromStdString(tip.mode)),int(i));
    }
    modes->setVisible(modes->count()>1);
    int target=0;
    if(memory) {
      const auto saved=memory->value("mode/"+editions->tabText(n)).toString();
      for(int i=0;i<modes->count();++i)
        if((localTips?modes->tabText(i):QString::fromUtf8(kModeGuides[modes->tabData(i).toInt()].mode))==saved)target=i;
    }
    modes->setCurrentIndex(target);
    render(target);
  };
  QObject::connect(modes,&QTabBar::currentChanged,&page,render);
  QObject::connect(editions,&QTabBar::currentChanged,&page,changeEdition);
  if(!editions->count()) {
    editions->hide();
    modes->hide();
    document->hide();
    label(tips,tr(L"暂无系统说明"),"sub");
  } else {
    if(memory) {
      auto saved=memory->value("edition").toString();
      if(game.id=="ibara" && saved=="PS2")saved="Arrange";
      QSignalBlocker block(editions);
      for(int i=0;i<editions->count();++i)if(editions->tabText(i)==saved)editions->setCurrentIndex(i);
    }
    changeEdition(editions->currentIndex());
    editions->setFocus();
  }
  if(editions->count() && !localTips)label(article,tr(L"资料来源"),"section");
  auto* sources=new QGridLayout;
  article->addLayout(sources);
  sources->setHorizontalSpacing(12);
  sources->setVerticalSpacing(4);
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
    }
    auto* group=groups[siteIndex];
    const int number=group->count()+1;
    link(group,number==1?site:QStringLiteral("[%1]").arg(number),QString::fromUtf8(source.url));
  }
  for(auto* group:groups)group->addStretch();
  article->addStretch();
  // With the guide hidden, leave surplus space below the ranking panel.
  auto* filler=new QWidget;
  stack->addWidget(filler,1);
  filler->setVisible(guide->isHidden() || !editions->count());
  if(auto* section=page.findChild<QTabBar*>("openRankings"))
    QObject::connect(section,&QTabBar::currentChanged,filler,[=](int n){
      filler->setVisible(n==1 || !editions->count());
      scroll->verticalScrollBar()->setValue(0);
    });
  if(big) {
    auto* help=label(outer,tr(L"↑↓ 滚动　←→ 切换　X 切换焦点　A 确认　B 返回"),"label",true);
    help->setAlignment(Qt::AlignCenter);
    help->setMargin(8);
  }
  // Embedded pages return an action through their local loop. A separate
  // window stays modeless and delivers its action when the user closes it.
  QEventLoop loop;
#ifdef _WIN32
  HWND child=nullptr;
  RECT bounds{};
#else
  const auto previousTitle=parent->windowTitle();
#endif
  if(detached) {
    CloseSide();
    page.EnableResize();
    page.setAttribute(Qt::WA_DeleteOnClose);
    page.setAttribute(Qt::WA_ShowWithoutActivating);
    page.winId();
    page.Restore();
    sideView=&page;
    QObject::connect(&page,&QDialog::finished,&page,[this,&page,callback=std::move(detachedAction)](int code){
      qApp->removeEventFilter(&page);
      page.Remember();
      sideView.clear();
      if(code==QDialog::Accepted && page.choice)callback(*page.choice);
    });
  } else {
    QObject::connect(&page,&QDialog::finished,&loop,&QEventLoop::quit);
#ifdef _WIN32
    if(!host)return {};
    page.winId();
    page.windowHandle()->setParent(host.get());
    GetClientRect(owner,&bounds);
    child=reinterpret_cast<HWND>(page.winId());
    page.resize(qRound(bounds.right/page.devicePixelRatioF()),qRound(bounds.bottom/page.devicePixelRatioF()));
#else
    parent->setWindowTitle(page.windowTitle());
    page.setGeometry(parent->rect());
#endif
  }
  page.show();
  page.raise();
#ifdef _WIN32
  if(!detached) {
    SetWindowPos(child,HWND_TOP,0,0,bounds.right,bounds.bottom,SWP_NOACTIVATE);
    SetFocus(child);
  }
#endif
  int badgeWidth=0;
  for(auto* box:platforms)badgeWidth=std::max(badgeWidth,box->sizeHint().width());
  scroll->StyleArrows();
  if(side)side->StyleArrows();
  auto margins=[stack,scroll,panel,navigationRow,versionRows,names,nameWidth,compactNameWidth,commandWidth,badgeWidth,side,sidebar,detached,sources,groups,metadataRows] {
    const int sourceColumns=std::clamp((scroll->width()-48)/210,1,3);
    if(sources->property("columns").toInt()!=sourceColumns) {
      sources->setProperty("columns",sourceColumns);
      for(int i=0;i<3;++i)sources->setColumnStretch(i,i<sourceColumns?1:0);
      for(int i=0;i<groups.size();++i) {
        if(groups[i]->parent())sources->removeItem(groups[i]);
        sources->addLayout(groups[i],i/sourceColumns,i%sourceColumns);
      }
    }
    const bool split=side && !side->isHidden();
    const int inset=split?std::max(24,(scroll->width()+side->width()-2320)/2):
                    scroll->width()<580?12:std::max(24,(scroll->width()-1120)/2);
    const int inner=split?14:inset;
    if(split)sidebar->setContentsMargins(inner,22,inset,22);
    const int available=scroll->width()-inset-inner-32-2*panel->frameWidth()-scroll->verticalScrollBar()->sizeHint().width();
    const int room=available-badgeWidth-commandWidth-24;
    const int sharedWidth=room>=compactNameWidth?std::min(room,nameWidth):nameWidth;
    const int spare=room-sharedWidth;
    const int extra=std::max(0,spare)/3;
    for(auto* row:metadataRows) {
      row->setDirection(available<commandWidth?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
      row->setSpacing(12+extra);
    }
    const int column=std::min(sharedWidth+extra,std::max(90,available-badgeWidth-12));
    for(auto* box:names)box->setFixedWidth(column);
    for(auto* row:versionRows) {
      const int needed=column+badgeWidth+row->itemAt(1)->sizeHint().width()+24;
      row->setDirection(available<needed?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
    }
    const int padding=scroll->width()<580?12:22;
    stack->setContentsMargins(inset,padding,inner,padding);
    if(detached)navigationRow->setContentsMargins(16,0,0,0);
    else navigationRow->setContentsMargins(inset,10,inset,10);
  };
  margins();
  QObject::connect(page.window()->windowHandle(),&QWindow::widthChanged,&page,margins);
  // Keep the edition and mode tabs above the document on short desktop windows.
  auto compact=[=,&page] {
    // Budget for the header, tabs, margins, and roughly ten lines of text.
    const int tabsHeight=editions->sizeHint().height()+(modes->isHidden()?0:modes->sizeHint().height()+14);
    const int expandedHeight=navigation->sizeHint().height()+summary->sizeHint().height()+
        versionTitle->sizeHint().height()+panel->sizeHint().height()+tabsHeight+
        44+5*14+44+10*manual->fontMetrics().lineSpacing();
    const bool shortPage=!big && editions->count() && page.height()<expandedHeight;
    const bool expanded=!shortPage || fold->isChecked();
    versionTitle->setVisible(!shortPage);
    fold->setVisible(shortPage);
    fold->setText((expanded?QStringLiteral("−  "):QStringLiteral("+  "))+versionTitle->text());
    summary->setVisible(expanded);
    panel->setVisible(expanded);
    stack->setSpacing(shortPage?8:14);
    tips->setSpacing(shortPage?8:14);
    document->setMinimumHeight(big?240:shortPage?94:170);
  };
  QObject::connect(fold,&QPushButton::toggled,&page,compact);
  QObject::connect(editions,&QTabBar::currentChanged,&page,compact);
  QObject::connect(page.window()->windowHandle(),&QWindow::widthChanged,&page,compact);
  QObject::connect(page.window()->windowHandle(),&QWindow::heightChanged,&page,compact);
  compact();
  page.versionRefresh.push_back(compact);
  if(editions->isVisibleTo(&page))editions->setFocus();
  else if(auto* toggle=page.findChild<QTabBar*>("openRankings"))toggle->setFocus();
  else back->setFocus();
  scroll->verticalScrollBar()->setValue(0);
  qApp->installEventFilter(&page);
  if(detached) {
    page.Align();
    instance.release();
    return {};
  }
  loop.exec();
  qApp->removeEventFilter(&page);
  page.hide();
#ifdef _WIN32
  if(IsWindow(owner))SetFocus(owner);
#else
  parent->setWindowTitle(previousTitle);
  parent->setFocus();
#endif
  return page.choice;
}
}
