#include "launcher/library_view.h"
#include "launcher/branding/wordmark.h"
#include "launcher/nickname.h"
#include "artwork.h"
#include "external_link_icon.h"
#include <QApplication>
#include <QFontDatabase>
#include <QPainterPath>
#include <QImageReader>
#ifdef _WIN32
#include <windows.h>
#endif

namespace cave::launcher {
namespace {
QString LoadTypeface(const wchar_t* resource,const char* filename) {
#ifdef _WIN32
  const auto entry=FindResourceW(nullptr,resource,RT_RCDATA);
  if(!entry)return {};
  const auto* data=static_cast<const char*>(LockResource(LoadResource(nullptr,entry)));
  if(!data)return {};
  // FreeType registers the face with Qt only. The native nickname edit uses GDI.
  DWORD count=0;
  AddFontMemResourceEx(const_cast<char*>(data),SizeofResource(nullptr,entry),nullptr,&count);
  const auto id=QFontDatabase::addApplicationFontFromData(
      QByteArray::fromRawData(data,SizeofResource(nullptr,entry)));
#else
  (void)resource;
  const auto id=QFontDatabase::addApplicationFont(QCoreApplication::applicationDirPath()+
                                                  "/share/fonts/"+QString::fromLatin1(filename));
#endif
  if(id<0) {
    qWarning("Cannot load launcher font %s",filename);
    return {};
  }
  return QFontDatabase::applicationFontFamilies(id).value(0);
}
}
QImage LabelInk(const QFont& font,const QString& text,QRgb color) {
  const auto size=QFontMetrics(font).size(Qt::TextSingleLine,text)+QSize(8,8);
  QImage image(size,QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);
  QPainter painter(&image);
  painter.setFont(font);
  painter.setPen(QColor::fromRgb(color));
  painter.drawText(image.rect(),Qt::AlignCenter|Qt::TextSingleLine,text);
  painter.end();
  QRect bounds;
  for(int y=0;y<image.height();++y) {
    const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));
    for(int x=0;x<image.width();++x)
      if(qAlpha(row[x]))bounds|=QRect(x,y,1,1);
  }
  return image.copy(bounds);
}
QString ScrollBarStyle(const DesktopPalette& palette) {
  const auto hex=[](QRgb c){return QColor::fromRgb(c).name();};
  return QStringLiteral(
    "QScrollBar:vertical{width:16px;background:%1;border:none;margin:0;}"
    "QScrollBar::handle:vertical{min-height:32px;margin:0 5px;background:%2;}"
    "QScrollBar::handle:vertical:hover{background:%3;}"
    "QScrollBar::handle:vertical:pressed{background:%4;}"
    "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;border:none;background:transparent;}"
    "QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical{background:transparent;}"
  ).arg(hex(palette.background),hex(palette.hover_border),hex(palette.muted_text),hex(palette.accent));
}
QFont LauncherFont(Language language) {
  static const auto family=LoadTypeface(L"WENYUAN_FONT","WenYuanRoundedSC-Regular.ttf");
  static const auto latin=LoadTypeface(L"SAIRA_FONT","Saira.ttf");
  // The bundled faces have no Hangul. Malgun Gothic ships with Windows; the Linux
  // package carries Noto Sans CJK, whose collection includes the KR face.
#ifdef _WIN32
  const QString hangul=QStringLiteral("Malgun Gothic");
#else
  const QString hangul=QStringLiteral("Noto Sans CJK KR");
#endif
  QFont font;
  QStringList families{latin,family,hangul};
  if(language==Language::Korean)families={latin,hangul,family};
  families.removeAll(QString());
  if(!families.empty())font.setFamilies(families);
  font.setWeight(QFont::Normal);
  font.setHintingPreference(QFont::PreferFullHinting);
#if QT_VERSION >= QT_VERSION_CHECK(6,7,0)
  font.setFeature("tnum",1);
#endif
  font.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias|QFont::NoSubpixelAntialias));
  return font;
}
void ApplyLauncherFont(Language language) {
  const auto font=LauncherFont(language);
  if(QApplication::font()!=font)QApplication::setFont(font);
}

namespace {
QRectF Rect(ViewRect r) { return {r.left,r.top,r.right-r.left,r.bottom-r.top}; }

std::wstring Wide(std::string_view value) {
  return QString::fromUtf8(value.data(),qsizetype(value.size())).toStdWString();
}

std::string Details(const Inspection& inspection) {
  auto result=inspection.reason.empty()?inspection.state:inspection.reason;
  if(!inspection.version.empty())result+="\n"+inspection.game+" "+inspection.version+" ("+inspection.layout+")";
  if (!inspection.problems.empty()) result+="\n"+inspection.problems.front();
  if (!inspection.missing_runtime.empty()) result+="\n"+inspection.missing_runtime.front();
  return result;
}
QImage LoadImage(unsigned id, const QString& file) {
#ifdef _WIN32
  (void)file;
  const auto resource=FindResourceW(nullptr,MAKEINTRESOURCEW(id),RT_RCDATA);
  const auto size=SizeofResource(nullptr,resource);
  const auto* bytes=static_cast<const uchar*>(LockResource(LoadResource(nullptr,resource)));
  auto image=QImage::fromData(bytes,size);
#else
  (void)id;
  QImage image(QCoreApplication::applicationDirPath()+"/share/"+file);
#endif
  if(image.isNull())throw std::runtime_error("Cannot load launcher artwork: "+file.toStdString());
  return image;
}

void Text(QPainter& canvas,std::wstring_view value,ViewRect area,float size,QRgb color,
          Qt::Alignment align=Qt::AlignLeft,bool wrap=false,bool underline=false,bool elide=false) {
  if(value.empty() || area.left>=area.right || area.top>=area.bottom)return;
  auto font=canvas.font();
  font.setPixelSize(qRound(size));
  font.setWeight(size>=20?QFont::DemiBold:QFont::Normal);
  font.setUnderline(underline);
  canvas.setFont(font);
  canvas.setPen(QColor::fromRgb(color));
  auto text=QString::fromWCharArray(value.data(),qsizetype(value.size()));
  if(elide)text=QFontMetrics(font).elidedText(text,Qt::ElideRight,int(area.right-area.left));
  // DirectWrite breaks long Japanese titles between ideographs.
  if(!(align & Qt::AlignVertical_Mask))align|=Qt::AlignTop;
  canvas.drawText(Rect(area),int(align) | (wrap?Qt::TextWordWrap:Qt::TextSingleLine),text);
}

void Box(QPainter& canvas,ViewRect area,QRgb fill,QRgb border=0) {
  canvas.setBrush(QColor::fromRgb(fill));
  canvas.setPen(border?QPen(QColor::fromRgb(border),1,Qt::SolidLine,Qt::SquareCap,Qt::MiterJoin):QPen(Qt::NoPen));
  canvas.drawRect(Rect(area));
}
void Outline(QPainter& canvas,ViewRect area,QRgb color,float weight) {
  canvas.setBrush(Qt::NoBrush);
  canvas.setPen(QPen(QColor::fromRgb(color),weight,Qt::SolidLine,Qt::SquareCap,Qt::MiterJoin));
  canvas.drawRect(Rect(area));
}
void Line(QPainter& canvas,QPointF a,QPointF b,QRgb color,float weight) {
  canvas.setPen(QPen(QColor::fromRgb(color),weight,Qt::SolidLine,Qt::FlatCap));
  canvas.drawLine(a,b);
}
// Crop the actual hinted glyphs, including Japanese and Latin ascenders.
// The chevron and label then share a center even at fractional scaling.
void DetailsBadge(QPainter& canvas,ViewRect badge,const wchar_t* caption,QRgb color) {
  const auto scale=canvas.device()->devicePixelRatioF();
  auto font=canvas.font();
  font.setPixelSize(qRound(11*scale));
  font.setWeight(QFont::Normal);
  font.setUnderline(false);
  const auto text=QString::fromWCharArray(caption);
  struct Ink { QFont font; QString text; QRgb color{}; QImage image; };
  static thread_local Ink cache;
  if(cache.text!=text || cache.font!=font || cache.color!=color) {
    cache={font,text,color,LabelInk(font,text,color)};
  }
  const auto& ink=cache.image;
  const int gap=qRound(5*scale),arm=qRound(3*scale);
  const auto center=Rect(badge).center()*scale;
  const int left=qRound(center.x()-(ink.width()+gap+arm)*.5);
  const int top=qRound(center.y()-ink.height()*.5);
  canvas.drawImage(QRectF(left/scale,top/scale,ink.width()/scale,ink.height()/scale),ink);
  const auto x=(left+ink.width()+gap)/scale,y=(top+ink.height()*.5)/scale;
  QPainterPath arrow;
  arrow.moveTo(x,y-arm/scale);
  arrow.lineTo(x+arm/scale,y);
  arrow.lineTo(x,y+arm/scale);
  canvas.strokePath(arrow,QPen(QColor::fromRgb(color),1.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
}

void Dot(QPainter& canvas,QPointF center,float radius,QRgb color) {
  canvas.setPen(Qt::NoPen);
  canvas.setBrush(QColor::fromRgb(color));
  canvas.drawEllipse(center,radius,radius);
}

void Button(QPainter& canvas,const DesktopPalette& colors,ViewRect r,std::wstring_view text,bool play=false,bool disabled=false,bool hovered=false) {
  const bool active=play&&!disabled;
  hovered=hovered&&!disabled;
  const auto fill=active?(hovered?colors.action_hover:colors.action):(disabled?colors.disabled:hovered?colors.hover:colors.card);
  Box(canvas,r,fill,active?fill:(hovered?colors.hover_border:colors.border));
  const auto color=active?colors.action_text:(disabled?colors.disabled_text:colors.secondary);
  if(!play) {
    Text(canvas,text,{r.left+6,r.top,r.right-6,r.bottom},12,color,Qt::AlignCenter);
    return;
  }
  // Center the visible glyphs, excluding unused ascent and descent in the font.
  const auto label=QString::fromWCharArray(text.data(),qsizetype(text.size()));
  auto font=canvas.font();
  font.setWeight(QFont::Normal);
  QRectF bounds;
  for(int size=15;size>=12;--size) {
    font.setPixelSize(size);
    bounds=QFontMetricsF(font,canvas.device()).tightBoundingRect(label);
    if(bounds.width()<=r.right-r.left-12)break;
  }
  canvas.setFont(font);
  canvas.setPen(QColor::fromRgb(color));
  canvas.drawText(Rect(r).center()-bounds.center(),label);
}

void ThemeButton(QPainter& canvas,const DesktopPalette& colors,ViewRect r,bool dark,bool hovered) {
  if(hovered)Box(canvas,r,colors.hover);
  canvas.save();
  canvas.translate(Rect(r).center());
  canvas.setPen(QPen(QColor::fromRgb(hovered?colors.text:colors.muted_text),1.45,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
  canvas.setBrush(Qt::NoBrush);
  if(dark) {
    canvas.drawEllipse(QPointF(),3.8,3.8);
    for(int i=0;i<8;++i) {
      canvas.drawLine(QPointF(0,-6.3),QPointF(0,-8.2));
      canvas.rotate(45);
    }
  } else {
    QPainterPath moon;
    moon.moveTo(1.7,-7.3);
    moon.cubicTo(-3.8,-6.9,-7.5,-3.1,-7.2,1.5);
    moon.cubicTo(-6.6,8.4,2.8,10.2,6.7,3.8);
    moon.cubicTo(0.2,5.4,-3.7,-2.1,1.7,-7.3);
    canvas.drawPath(moon);
  }
  canvas.restore();
}

const Artwork& CoverLayout(size_t index) {
  static constexpr Artwork local{{},0,.5f,true,{},{}};
  if(index<kCoverArtwork.size())return kCoverArtwork[index];
  const auto* e=nativeRegistry.Find(LauncherCatalogue()[index].id);
  if(e && e->cover.empty())
    for(const auto& art:kCoverArtwork)if(art.game==e->title)return art;
  return local;
}

ViewRect ArtworkSource(const QImage& image,const Artwork& artwork) {
  const auto w=float(image.width()),h=float(image.height());
  const auto& t=artwork.trim;
  return {w*t[0],h*t[1],w*(1-t[2]),h*(1-t[3])};
}

void Bitmap(QPainter& canvas,const QImage& image,ViewRect destination,ViewRect source,float opacity=1) {
  canvas.save();
  canvas.setOpacity(canvas.opacity()*opacity);
  canvas.drawImage(Rect(destination),image,Rect(source));
  canvas.restore();
}
} // namespace

std::wstring NicknameDisplayDetails(const Ini& ini,std::string_view nickname,const fs::path& root,Language language) {
  const auto issues=NicknameIssues(ini,nickname,root);
  const auto T=[language](std::wstring_view key){return Translate(language,key);};
  std::wstring details;
  std::vector<bool> printed(issues.size());
  for(size_t index=0;index<issues.size();++index) {
    if(printed[index])continue;
    const auto& item=issues[index];
    for(size_t other=index;other<issues.size();++other) {
      const auto& match=issues[other];
      if(match.native_name!=item.native_name || match.missing!=item.missing || match.alias!=item.alias || match.shortened!=item.shortened)continue;
      if(other!=index)details+=L" / ";
      details+=Wide(match.game->DisplayName());
      if(!match.version.empty())details+=L" ("+Wide(match.version)+L")";
      printed[other]=true;
    }
    details+=L"\n";
    if(!item.missing.empty()) {
      details+=T(L"不支持的字符：");
      for(const auto cp:item.missing) {
        details+=L"「"+QString::fromUcs4(&cp,1).toStdWString()+L"」("+
                 QString::asprintf("U+%04X",unsigned(cp)).toStdWString()+L") ";
      }
      details+=L"\n";
    }
    details+=item.alias?T(L"游戏内显示名："):T(L"传入游戏的显示名：");
    details+=Wide(item.native_name)+L"\n";
    if(!item.alias && !item.missing.empty())details+=std::wstring(T(L"其中缺少字形的字符无法正常显示。"))+L"\n";
    if(item.shortened)details+=std::wstring(T(L"超出游戏昵称长度的部分会截短。"))+L"\n";
    details+=L"\n";
  }
  return details;
}

const QImage& LibraryRenderer::Image(size_t index,bool grey) {
  auto& image=covers.at(index);
  if(image.isNull()) {
    const auto& artwork=CoverLayout(index);
    if(artwork.resource) {
      image=LoadImage(artwork.resource,QString::fromUtf8(artwork.file.data(),qsizetype(artwork.file.size())));
    } else if(const auto* e=nativeRegistry.Find(LauncherCatalogue()[index].id)) {
      if(!e->cover.empty()) {
        QImageReader reader(QString::fromStdString(Utf8(e->cover)));
        const auto size=reader.size();
        if((reader.format()=="jpeg" || reader.format()=="png") && !size.isEmpty() &&
           size.width()<=4096 && size.height()<=4096) {
          reader.setScaledSize(size.scaled(800,1200,Qt::KeepAspectRatio));
          image=reader.read();
        }
      }
      if(image.isNull()) {
        image=QImage(400,560,QImage::Format_RGB32);
        image.fill(0xff222339);
        QPainter painter(&image);
        painter.setFont(LauncherFont(language));
        Text(painter,Wide(e->platform),{28,36,372,90},20,0xffcfacff);
        Text(painter,Wide(e->name),{28,160,372,520},34,0xfff7f5ff,Qt::AlignLeft,true);
      }
    }
  }
  if(!grey)return image;
  auto& muted=grey_covers.at(index);
  if(muted.isNull()) {
    muted=image.convertToFormat(QImage::Format_ARGB32);
    for(int y=0;y<muted.height();++y) {
      auto* line=reinterpret_cast<QRgb*>(muted.scanLine(y));
      for(int x=0;x<muted.width();++x) {
        const auto pixel=line[x];
        const int l=(77*qRed(pixel)+150*qGreen(pixel)+29*qBlue(pixel)+128)>>8;
        line[x]=qRgba(l,l,l,qAlpha(pixel));
      }
    }
  }
  return muted;
}

std::wstring_view CardProject(const Game& game,const Row& row,bool eandis) {
  if(auto* active=ActiveProvider(game,row,eandis))return active->project;
  return {};
}
static bool HasEvacBuild(const Game& game) {
  return game.backend!="external" && game.backend!="arcade";
}
static bool CanSwitchVersion(const Game& game) {
  return !game.coming_soon && GameProviders(game.id).size()+(HasEvacBuild(game)?1u:0u)>1;
}
ExternalHit CardControlAt(size_t index,const Row& row,bool eandis,ViewRect card,float x,float y) {
  if(Inside(LayoutDetails(card),x,y))return {ExternalControl::Details,{},index};
  if(Inside(LayoutVersion(card),x,y) && CanSwitchVersion(LauncherCatalogue()[index]))
    return {ExternalControl::Version,{},index};
  if(Inside(LayoutProjectIcon(card),x,y)) {
    const auto url=CardProject(LauncherCatalogue()[index],row,eandis);
    if(!url.empty())return {ExternalControl::ProjectIcon,url,index};
  }
  return {};
}

const Provider* ActiveProvider(const Game& game,const Row& row,bool eandis) {
  if(row.provider)return row.provider;
  if(game.id=="sdoj" && eandis)return &BundledProvider(game.id,Adapter::Sdoj);
  if(FindArcadeRecomp(game.id))return &BundledProvider(game.id,Adapter::Arcade);
  return nullptr;
}

std::vector<VersionAction> LibraryRenderer::VersionActions(const Game& game,const Row& row,bool eandis) const {
  std::vector<VersionAction> choices;
  const auto* active=ActiveProvider(game,row,eandis);
  if(HasEvacBuild(game))
    choices.push_back({nullptr,L"EVAC",!active && !row.configuredProvider});
  const auto entries=RegisteredProviders(game.id);
  for(auto* p:entries) {
    const auto& state=providers.State(*p);
    auto label=Wide(p->repository);
    if(!state.version.empty())label+=L"   "+Wide(state.version);
    choices.push_back({p,label,p==active});
  }
  for(auto* p:entries) {
    if(!p->builds.contains(kProviderTarget))continue;
    const auto& state=providers.State(*p);
    auto label=std::wstring(T(!state.installed?L"安装":state.Newer()?L"更新":L"已安装"));
    label+=L"   "+Wide(p->repository);
    if(state.Newer())label+=L"   "+Wide(state.latest);
    choices.push_back({p,label,false,true});
  }
  return choices;
}

std::wstring VersionName(const Game& game,const Row& row,bool eandis) {
  if(game.coming_soon)return {};
  const auto* provider=ActiveProvider(game,row,eandis);
  if(provider)return Wide(provider->repository.substr(0,provider->repository.find('/')));
  if(row.configuredProvider || game.backend=="external")return L"…";
  return L"EVAC";
}

std::wstring LauncherCaption() {
  static const auto caption=std::wstring(L"EVAC PC LABEL")+L" v"+Wide(cave::launcher::kProductVersion);
  return caption;
}
std::wstring Status(const Inspection& inspection,Language language) {
  const auto T=[&](std::wstring_view key){return Translate(language,key);};
  const auto& state=inspection.state;
  if (state=="provider_setup") return T(L"设置第三方版本");
  if (state=="ready") return T(L"已就绪");
  if (state=="needs_verification") return T(L"数据已找到 · 启动时校验");
  if (state=="missing_data") return T(L"未找到游戏数据");
  if (state=="incomplete_data") return T(L"游戏数据不完整");
  if (state=="nested_data") return T(L"解压目录层级不正确");
  if (state=="raw_disc_image") return T(L"请选择已解密的 PS4 游戏目录");
  if (state=="unknown_layout") return T(L"请检查游戏数据目录");
  if (state=="unsupported_version") return T(L"数据版本不支持");
  if (state=="title_update_failed") return T(L"无法解包游戏更新 · 点击详情");
  if (state=="not_built") return T(L"此构建未包含这款游戏");
  if (state=="missing_runtime") return T(L"运行组件不可用");
  if (state=="arcade_program_missing") return T(FindArcadeRecomp(inspection.game)->setup_title);
  if (state=="arcade_rom_missing") return T(FindArcadeRecomp(inspection.game)->rom_hint);
  if (state=="invalid_config") return T(L"配置有误 · 请检查 config.ini");
  if (state=="invalid_path") return T(L"数据路径不可用");
  if (state=="not_integrated") return T(L"正在接入");
  if (state=="coming_soon") return T(L"敬请期待");
  return T(L"正在检测…");
}
bool CanPlay(const Inspection& inspection) {return inspection.state=="ready" || inspection.state=="needs_verification";}
std::wstring GameDataDetails(const fs::path& root,const Game& game,const Row& row,Language language) {
  const auto T=[language](std::wstring_view key){return Translate(language,key);};
  std::wstring body=Wide(game.DisplayName())+L"\n"+Status(row.inspection,language)+L"\n"+Wide(Utf8(row.inspection.data_dir));
  if(const auto* arcade=FindArcadeRecomp(game.id))body+=L"\n"+std::wstring(T(arcade->edition))+L"\n"+std::wstring(arcade->project_name)+L" · CapsLock4284";
  if(row.provider)body+=L"\n"+row.provider->project;
  if(!CanPlay(row.inspection))body+=L"\n"+Wide(Details(row.inspection));
  if(!row.inspection.missing_runtime.empty()) {
    body+=L"\n\n"+std::wstring(T(L"无法读取以下运行组件："));
#ifdef _WIN32
    for(const auto& issue:InspectRuntime(game,root)) {
      const auto* kind=issue.kind=="missing"?T(L"文件不存在"):issue.kind=="not_file"?T(L"路径是文件夹"):T(L"文件无法访问");
      body+=L"\n"+Wide(Utf8(DataChild(root,issue.path)))+L"\n  "+kind+L" (Windows "+std::to_wstring(issue.error)+L")";
    }
    body+=L"\n\n"+std::wstring(T(L"请重新解压程序包并替换同名文件，然后按 F5。若文件存在但无法访问，请检查文件权限或占用。仍有问题可点击上传日志。"));
#else
    for(const auto& path:row.inspection.missing_runtime)body+=L"\n"+Wide(path);
#endif
  }
  if(!row.provider && !game.content.empty()) {
    const auto configured=Ini::Load(ConfigPath(root)).ContentDirectory(game,row.inspection.data_dir);
    const auto source=configured.empty()?fs::path{}:Resolve(root,configured);
    body+=L"\n\n"+std::wstring(T(L"DLC 查找目录："))+(source.empty()?T(L"已禁用"):Wide(Utf8(source)));
    for(const auto& item:InspectContent(game,source,CheckLevel::Quick)) {
      const auto* status=item.state==DataState::Verified?T(L"已就绪"):
        item.state==DataState::Unverified?T(L"数据已找到 · 启动时校验"):
        item.state==DataState::Missing?T(L"未安装"):
        item.state==DataState::Nested?T(L"解压目录层级不正确"):
        item.state==DataState::Incomplete?T(L"资源不完整或不匹配"):T(L"数据路径不可用");
      body+=L"\n\n"+Wide(item.name)+L" — "+status;
      if(!item.container.empty())body+=L"\n"+Wide(Utf8(item.container));
      else if(!item.directory.empty())body+=L"\n"+Wide(Utf8(item.directory));
      if(!item.problems.empty())body+=L"\n"+Wide(item.problems.front());
    }
  }
  const auto music_warning=cave::launcher::ArrangeWarning(row.arrange,language);
  if(!music_warning.empty())body+=L"\n\n"+music_warning;
  return body;
}
bool ArcadeNeedsSetup(const Inspection& inspection) {
  return inspection.state=="arcade_program_missing" || inspection.state=="arcade_rom_missing";
}
size_t MoveDesktopCard(const Layout& layout,size_t current,MenuKey key) {
  if(current>=layout.game_count)return current;
  const auto columns=layout.columns(), last=layout.game_count-1;
  switch(key) {
  case MenuKey::Up:return current>=columns?current-columns:current;
  case MenuKey::Down:return std::min(current+columns,last);
  case MenuKey::Left:return current?current-1:current;
  case MenuKey::Right:return std::min(current+1,last);
  default:return current;
  }
}
DesktopFooterActions FooterActions(const Game* game,const Inspection& inspection,bool sdoj_external,
                                  bool occupied,LauncherFeatures features) {
  const bool selected=game && !occupied;
  const bool external=selected && game->id=="sdoj" && sdoj_external && inspection.state!="not_built";
  return {
    .data=selected && !game->coming_soon,
    .upload_file=selected && features.uploads,
    .controls=selected && features.controls && !FindArcadeRecomp(game->id),
    .upload_logs=!occupied && features.uploads,
    .big_picture=!occupied,
    .launch=selected && (external || CanPlay(inspection) || inspection.state=="provider_setup" || ArcadeNeedsSetup(inspection))
  };
}
bool DesktopFooterActions::AllowsFocus(int slot) const {
  switch(slot) {
  case 1:case 5:case 6:case 7:case 11:case 12:return false;
  case 8:return launch;
  case 9:return big_picture;
  default:return true;
  }
}
void LibraryRenderer::Card(QPainter& canvas,const std::vector<Row>& rows,
            size_t index,ViewRect rectangle,size_t selected,int hover,bool hidden,
            bool sdoj_external,ExternalHit external_hover) {
    const auto& colors=Colors();
    const auto& game=LauncherCatalogue()[index];const bool soon=game.coming_soon;
    const auto* active=ActiveProvider(game,rows[index],sdoj_external);
    const auto [red,green]=providers.Dots(game.id,active);
    const auto version=providers.Installing(game.id)?std::wstring(T(L"正在安装…")):VersionName(game,rows[index],sdoj_external);
    const auto project=CardProject(game,rows[index],sdoj_external);
    const auto hovered=external_hover==ExternalHit{ExternalControl::Details,{},index};
    const bool missing=cave::launcher::MissingGameData(rows[index].inspection);
    const bool muted=soon||missing||hidden;
    const auto color=muted?colors.muted_card:colors.card;
    Box(canvas,rectangle,color);
    const auto border=selected==index?colors.selection:(hover==int(index)?colors.hover_border:colors.border);
    const auto inset=cave::launcher::kCoverInset;
    const ViewRect art{rectangle.left+inset,rectangle.top+inset,rectangle.right-inset,rectangle.bottom-74};
    const auto& bitmap=Image(index,muted);
    const auto& artwork=CoverLayout(index);
    const auto source=ArtworkSource(bitmap,artwork);
    const float width=source.right-source.left,height=source.bottom-source.top;
    const float scale=artwork.contain?std::min((art.right-art.left)/width,(art.bottom-art.top)/height):
                                      std::max((art.right-art.left)/width,(art.bottom-art.top)/height);
    const float x=art.left-((width*scale)-(art.right-art.left))*.5f;
    const float y=artwork.contain?art.top:art.top-((height*scale)-(art.bottom-art.top))*artwork.focus_y;
    const ViewRect cover{x,y,x+width*scale,y+height*scale};
    canvas.save();
    canvas.setClipRect(Rect(art),Qt::IntersectClip);
    Bitmap(canvas,bitmap,cover,source,soon?.26f:(muted?.55f:1.f));
    canvas.restore();
    if(soon || hidden) {
      const ViewRect label{art.left,art.bottom-29,art.right,art.bottom};
      auto label_color=QColor::fromRgb(colors.background);
      label_color.setAlpha(222);
      canvas.fillRect(Rect(label),label_color);
      Text(canvas,T(hidden?L"已隐藏":L"敬请期待"),{label.left+10,label.top+6,label.right-10,label.bottom},11,colors.muted_text);
    }
    const auto left=rectangle.left+12;
    const auto icon=LayoutProjectIcon(rectangle);
    const auto title_right=project.empty()?rectangle.right-12:icon.left-2;
    if(!project.empty()) {
      const bool over=external_hover==ExternalHit{ExternalControl::ProjectIcon,project,index};
      if(over)Box(canvas,icon,colors.hover);
      DrawExternalLinkIcon(canvas,{icon.left+6,icon.top+6},over?colors.accent:colors.muted_text);
    }
    // Keep the English name out of the version / details row. Measure once
    // per label and condense only the titles wider than their allotted line.
    auto nameLine=[&](std::string_view name,float top,float right,int size,QRgb ink) {
      const auto value=QString::fromUtf8(name.data(),qsizetype(name.size()));
      auto font=canvas.font();
      font.setPixelSize(size);font.setWeight(QFont::Normal);font.setUnderline(false);
      const auto width=QFontMetricsF(font).horizontalAdvance(value);
      if(width>right-left)font.setStretch(std::max(1,int(99*(right-left)/width)));
      canvas.save();canvas.setFont(font);canvas.setPen(QColor::fromRgb(ink));
      canvas.drawText(QRectF(left,top,right-left,20),Qt::AlignLeft|Qt::AlignVCenter|Qt::TextSingleLine,value);
      canvas.restore();
    };
    nameLine(game.DisplayName(),rectangle.bottom-69,title_right,13,
             muted?colors.muted_text:(selected==index?colors.accent:colors.text));
    if(game.name!=game.DisplayName())
      nameLine(game.name,rectangle.bottom-48,rectangle.right-12,11,colors.secondary);
    const auto badge=LayoutDetails(rectangle);
    const auto center=(badge.top+badge.bottom)*.5f;
    if(CanSwitchVersion(game)) {
      const auto target=LayoutVersion(rectangle);
      const bool over=external_hover==ExternalHit{ExternalControl::Version,{},index};
      if(over)Box(canvas,target,colors.hover);
      const auto ink=muted&&!over?colors.muted_text:colors.accent;
      if(!over) {
        QPainterPath arrows;
        arrows.moveTo(left,center-2);arrows.lineTo(left+10,center-2);arrows.lineTo(left+7,center-5);
        arrows.moveTo(left+10,center+2);arrows.lineTo(left,center+2);arrows.lineTo(left+3,center+5);
        canvas.strokePath(arrows,QPen(QColor::fromRgb(ink),1.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
      }
      Text(canvas,over?T(L"切换版本"):version,{left+(over?0:15),target.top,target.right-2,target.bottom},11,
           ink,Qt::AlignLeft|Qt::AlignVCenter,false,false,true);
    } else {
      Text(canvas,version,{left,badge.top,badge.left-(red&&green?25:12),badge.bottom},11,
           muted?colors.muted_text:colors.secondary,Qt::AlignLeft|Qt::AlignVCenter,false,false,true);
    }
    if(hovered)Box(canvas,badge,colors.hover);
    DetailsBadge(canvas,badge,T(L"详情"),colors.accent);
    if(red)Dot(canvas,{badge.left-5,center},4,0xe44545);
    if(green)Dot(canvas,{badge.left-(red?16:5),center},4,0x21ac73);
    Outline(canvas,rectangle,border,selected==index?2.5f:1.f);
  }
void LibraryRenderer::DrawBigPicture(QPainter& canvas, const BigPictureLayout& view,
                      const std::vector<Row>& rows, const cave::launcher::GameLibrary& library,
                      std::wstring_view message, bool busy, bool menu, size_t menu_selection,bool sdoj_external) {
    constexpr QRgb background=0x141520, panel=0x202332, text=0xf7f5ff, secondary=0xbfc1d1, accent=0xcfacff;
    const float scale=view.Scale(), margin=view.Margin();
    canvas.setFont(LauncherFont(language));
    canvas.setRenderHints(QPainter::TextAntialiasing|QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    Box(canvas,{0,0,view.width,view.height},background);
    const auto fill=[&](ViewRect area,QRgb color){Box(canvas,area,color);};
    const auto outline=[&](ViewRect area,QRgb color,float weight){Outline(canvas,area,color,weight*scale);};
    const auto label=[&](std::wstring_view value, ViewRect area, float size, QRgb color,
                         Qt::Alignment align=Qt::AlignLeft, bool wrap=false) {
      Text(canvas,value,area,std::round(size*scale),color,align,wrap);
    };
    const auto desktop=view.DesktopButton();
    fill(desktop,panel);
    label(T(L"桌面模式"),{desktop.left,desktop.top+7*scale,desktop.right,desktop.bottom},15,text,Qt::AlignHCenter);
    label(LauncherCaption(),{margin,19*scale,desktop.left-12*scale,59*scale},28,text);

    if(view.count) {
      label(std::to_wstring(view.Page()+1)+L" / "+std::to_wstring(view.PageCount()),
          {margin,62*scale,view.width-margin,86*scale},14,secondary,Qt::AlignRight);
    }
    for(size_t position=view.First();position<view.Last();++position) {
      const size_t index=library.visible[position];
      const bool selected=position==view.selected;
      const auto& game=LauncherCatalogue()[index];
      const bool available=CanPlay(rows[index].inspection) || (game.id=="sdoj" && sdoj_external && rows[index].inspection.state!="not_built");
      const auto& bitmap=Image(index,!available);
      const auto& artwork=CoverLayout(index);
      const auto source=ArtworkSource(bitmap,artwork);
      const auto aspect=(source.right-source.left)/(source.bottom-source.top);
      const auto cover=view.Cover(position,aspect);
      if(cover.bottom<=cover.top)continue;
      const auto padding=view.CoverPadding();
      const ViewRect frame{cover.left-padding,cover.top-padding,cover.right+padding,cover.bottom+padding};
      fill(frame,panel);
      Bitmap(canvas,bitmap,cover,source,available?1.f:.57f);
      if(selected)outline(frame,accent,3);
    }

    const float footer=view.height-119*scale;
    fill({0,footer,view.width,view.height},panel);
    bool play=false,setup=false;
    if(view.count) {
      const auto index=library.visible[view.selected];
      const auto& inspection=rows[index].inspection;
      const auto& game=LauncherCatalogue()[index];
      const bool sdoj=game.id=="sdoj",external=sdoj&&sdoj_external&&inspection.state!="not_built";
      play=external||CanPlay(inspection);
      setup=ArcadeNeedsSetup(inspection) || inspection.state=="provider_setup";
      auto title=Wide(game.DisplayName());
      if(rows[index].provider)title+=L"   ·   "+Wide(rows[index].provider->id);
      if(sdoj && external)title+=L"   ·   SDOJ-Recomp (eandis)";
      if(const auto* arcade=FindArcadeRecomp(game.id)){title+=L"   ·   ";title+=arcade->project_name;}
      label(title,{margin,footer+8*scale,view.width-margin,footer+48*scale},24,text);
      const auto caption=message.empty() ? (external?L"SDOJ-Recomp":std::wstring(Status(inspection,language))) : std::wstring(message);
      label(caption,{margin,footer+46*scale,view.width-margin,footer+78*scale},15,secondary);
    } else {
      label(T(L"没有可显示的游戏"),{margin,footer+11*scale,view.width-margin,footer+54*scale},22,text);
    }
    const float control_top=footer+86*scale;
    const float control_width=(view.width-2*margin)/4;
    auto controls=[&](size_t item,const wchar_t* value) {
      const auto left=margin+item*control_width;
      label(value,{left,control_top,left+control_width,view.height},15,secondary,Qt::AlignHCenter);
    };
    controls(0,T(L"方向键　选择"));
    if(play && !busy)
      controls(1,T(L"A / Enter　启动"));
    else if(setup && !busy)
      controls(1,T(L"A / Enter　安装"));
    if(view.count)controls(2,T(L"X / F1　详情"));
    controls(3,T(L"B / Esc　返回"));

    if(!menu)return;
    canvas.fillRect(QRectF(0,0,view.width,view.height),QColor(20,21,32,219));
    const std::array actions{T(L"桌面模式"),T(L"退出启动器")};
    for(size_t item=0;item<actions.size();++item) {
      const auto bounds=view.MenuItem(item);
      fill(bounds,panel);
      if(item==menu_selection)outline(bounds,accent,2);
      label(actions[item],{bounds.left,bounds.top+9*scale,bounds.right,bounds.bottom},18,text,Qt::AlignHCenter);
    }
  }
void LibraryRenderer::Draw(QPainter& canvas,const Layout& layout,const std::vector<Row>& rows,size_t selected,int hover,bool busy,
            std::wstring_view message,std::string_view running_game,bool preview,int focus,
            std::wstring_view override_hint,const cave::launcher::GameLibrary* library,bool update_ready,
            const CardDrag* drag,int button_hover,bool sdoj_external,ExternalHit external_hover) {
    const auto& colors=Colors();
    const bool running=!running_game.empty();
    canvas.setFont(LauncherFont(language));
    canvas.setRenderHints(QPainter::TextAntialiasing|QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    const auto margin=layout.margin();
    Box(canvas,{0,0,layout.width,layout.height},colors.background);
    const auto brand=layout.brand();
    if(!qEnvironmentVariableIsSet("EVAC_LEGACY_LOGO")) {
      DrawBrand(canvas,Rect(brand),dark,colors.text);
    } else {
      if(logo.isNull())logo=LoadImage(kBrandLogoResource,"evac-logo.png");
      if(dark && dark_logo.isNull()) {
        dark_logo=logo.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter tint(&dark_logo);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tint.fillRect(dark_logo.rect(),QColor::fromRgb(colors.text));
      }
      const auto scale=std::min((brand.right-brand.left)/logo.width(),(brand.bottom-brand.top)/logo.height());
      canvas.drawImage(QRectF(brand.left,brand.top,logo.width()*scale,logo.height()*scale),dark?dark_logo:logo);
    }
    for(int slot:{4,10,kSideFocus,9,14}) {
      const auto r=layout.focus_button(slot);
      const bool hot=button_hover==slot || focus==slot;
      if(hot)Box(canvas,r,colors.hover);
      canvas.save();
      canvas.translate(Rect(r).center());
      canvas.setPen(QPen(QColor::fromRgb(hot?colors.accent:colors.secondary),1.65,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
      canvas.setBrush(Qt::NoBrush);
      if(slot==4) {
        QPainterPath gear;
        for(int i=0;i<8;++i) {
          QTransform rot; rot.rotate(i*45);
          auto point=rot.map(QPointF(-3,-6.4));
          if(i)gear.lineTo(point);else gear.moveTo(point);
          gear.lineTo(rot.map(QPointF(-1.8,-6.9)));
          gear.lineTo(rot.map(QPointF(-1.4,-9.2)));
          gear.lineTo(rot.map(QPointF(1.4,-9.2)));
          gear.lineTo(rot.map(QPointF(1.8,-6.9)));
        }
        gear.closeSubpath();
        canvas.drawPath(gear);
        canvas.drawEllipse(QPointF(),3.,3.);
      } else if(slot==10) {
        canvas.drawEllipse(QPointF(),8.8,8.8);
        canvas.drawEllipse(QPointF(),3.9,8.8);
        canvas.drawLine(QPointF(-8.8,0),QPointF(8.8,0));
      } else if(slot==kSideFocus) {
        canvas.drawRect(QRectF(-10,-7.5,20,15));
        canvas.drawLine(QPointF(1,-7),QPointF(1,7));
        canvas.fillRect(QRectF(3,-5.5,5,11),canvas.pen().color());
      } else if(slot==9) {
        for(int k=0;k<4;++k) {
          canvas.drawLine(-8,-3,-8,-8);
          canvas.drawLine(-8,-8,-3,-8);
          canvas.rotate(90);
        }
      }
      canvas.restore();
    }
    ThemeButton(canvas,colors,layout.theme_button(),dark,button_hover==kThemeFocus);
    const int tool=button_hover>=0?button_hover:focus;
    const wchar_t* hint=nullptr;
    switch(tool) {
      case 4:hint=L"设置";break;
      case 10:hint=L"语言";break;
      case kSideFocus:hint=L"独立详情窗口";break;
      case 9:hint=L"大屏模式";break;
      case 14:hint=library && library->show_hidden?L"收起已隐藏的游戏":L"显示已隐藏的游戏";break;
      case kThemeFocus:hint=dark?L"切换到浅色主题":L"切换到深色主题";break;
    }
    if(hint)Text(canvas,T(hint),layout.theme_hint(),11,colors.muted_text,Qt::AlignRight);
    {
      const auto eye=layout.hidden_games();
      const QPointF center=Rect(eye).center();
      const auto color=library && library->show_hidden?colors.accent:colors.secondary;
      canvas.setPen(QPen(QColor::fromRgb(color),1.35));
      canvas.setBrush(Qt::NoBrush);
      canvas.drawEllipse(center,8.,5.);
      Dot(canvas,center,2.2f,color);
      if(!library || !library->show_hidden)Line(canvas,center+QPointF(-8,7),center+QPointF(8,-7),color,1.35f);
    }
    if(update_ready)Dot(canvas,Rect(layout.update_badge()).center(),4.5f,0xb93836);
    {
      const auto r=layout.nickname();
      Box(canvas,r,busy||running?colors.background:colors.card,focus==2?colors.selection:colors.border);
      if(preview)Text(canvas,L"Player",{r.left+6,r.top+6,r.right-6,r.bottom},13,colors.text);
    }
    if(preview) {
      Button(canvas,colors,layout.save(),T(L"保存"),false,true);
    }
    Text(canvas,T(L"排行榜昵称"),layout.nickname_label(),12,colors.muted_text,Qt::AlignRight|Qt::AlignVCenter);
    canvas.save();
    canvas.setClipRect(Rect({0,layout.header()-2,layout.width,layout.footer()}),Qt::IntersectClip);
    for (size_t position=0;position<layout.game_count;++position) {
      const auto index=library?library->visible[position]:position;
      const auto rectangle=layout.card(position);if(rectangle.bottom<layout.header() || rectangle.top>layout.footer())continue;
      if(drag && drag->game==index) {
        Box(canvas,rectangle,colors.hover,colors.hover_border);
        continue;
      }
      Card(canvas,rows,index,rectangle,selected,hover,library&&library->Hidden(index),sdoj_external,external_hover);
    }
    if(drag) {
      if(drag->insertion)Box(canvas,*drag->insertion,colors.selection);
      const auto r=drag->rectangle;
      canvas.save();
      canvas.setOpacity(.12);
      Box(canvas,{r.left-3,r.top+3,r.right+3,r.bottom+9},colors.text);
      canvas.setOpacity(.94);
      Card(canvas,rows,drag->game,r,drag->game,-1,library&&library->Hidden(drag->game),sdoj_external);
      canvas.restore();
    }
    canvas.restore();
    const bool has_games=layout.game_count!=0;
    const auto& inspection=rows[selected].inspection;
    const auto actions=FooterActions(has_games?&LauncherCatalogue()[selected]:nullptr,
                                     inspection,sdoj_external,busy||running,rows[selected].provider?LauncherFeatures{false,features.uploads}:features);
    const bool external=has_games && LauncherCatalogue()[selected].id=="sdoj" && sdoj_external && inspection.state!="not_built";
    const bool setup=has_games && ArcadeNeedsSetup(inspection);
    const auto project=has_games && !busy && !running?
        CardProject(LauncherCatalogue()[selected],rows[selected],sdoj_external):std::wstring_view{};
    const bool show_project=!project.empty();
    const auto project_link=layout.project_link(project);
    const bool stacked=show_project && project_link.left==margin;
    const float offset=stacked?13.f:0.f;
    Text(canvas,has_games?Wide(LauncherCatalogue()[selected].DisplayName()):T(L"没有显示的游戏"),
        {margin,layout.height-90-offset,layout.play().left-18,layout.height-61-offset},18,colors.text);
    const auto status=running?T(L"请先退出正在运行的游戏"):busy?T(L"正在读取／校验所选游戏…"):
        external?L"SDOJ-Recomp (eandis)":has_games?Status(inspection,language):L"";
    const auto status_right=show_project && !stacked?project_link.left-8:layout.play().left-18;
    Text(canvas,status,{margin,layout.height-60-offset,status_right,layout.height-39-offset},
        11,CanPlay(inspection)?colors.accent:colors.warning);
    if(show_project && project_link.right>project_link.left)
      Text(canvas,project,project_link,11,external_hover.control==ExternalControl::ProjectLink?colors.accent:colors.selection,
          Qt::AlignLeft,false,true);
    const bool installing=has_games && providers.Installing(LauncherCatalogue()[selected].id);
    Button(canvas,colors,layout.play(),installing?T(L"正在安装…"):running?T(L"游戏运行中"):inspection.state=="provider_setup"?T(L"设置第三方版本"):setup?T(FindArcadeRecomp(inspection.game)->setup_title):T(L"启动游戏"),true,
        installing || !actions.launch,button_hover==8);
    if (focus==4 || focus==8 || focus==9 || focus==10 || focus==kSideFocus || focus==14 || focus==kThemeFocus || (focus==15 && update_ready) ||
        (focus==kProjectLinkFocus && show_project)) {
      const auto rectangle=focus==kProjectLinkFocus?project_link:layout.focus_button(focus);
      Outline(canvas,{rectangle.left-3,rectangle.top-3,rectangle.right+3,rectangle.bottom+3},colors.selection,2);
    }
    const auto music_warning=cave::launcher::ArrangeWarning(rows[selected].arrange,language);
    Text(canvas,!busy && !music_warning.empty()?music_warning:busy||running||override_hint.empty()?message:override_hint,
        {margin,layout.height-37,layout.play().left-18,layout.height-16},11,colors.muted_text);
    if (preview) Text(canvas,T(L"视觉预览 · 安装状态为示例"),{margin+200,layout.height-12,layout.width-margin,layout.height},10,colors.muted_text,Qt::AlignRight);
  }
} // namespace cave::launcher
