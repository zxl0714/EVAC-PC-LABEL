#include "launcher/library_view.h"
#include "launcher/nickname.h"
#include "artwork.h"
#include <QCoreApplication>
#include <QProcess>
#include <QFontDatabase>
#include <QPainterPath>
#ifdef _WIN32
#include <windows.h>
#endif

namespace cave::launcher {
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
          Qt::Alignment align=Qt::AlignLeft,bool wrap=false,bool underline=false) {
  if(value.empty() || area.left>=area.right || area.top>=area.bottom)return;
  QFont font;
  font.setFamilies({"Segoe UI","Selawik","Microsoft YaHei UI","Yu Gothic UI","Noto Sans CJK JP","sans-serif"});
  font.setPixelSize(qRound(size));
  font.setWeight(size>=20?QFont::DemiBold:QFont::Normal);
  font.setUnderline(underline);
  canvas.setFont(font);
  canvas.setPen(QColor::fromRgb(color));
  auto text=QString::fromWCharArray(value.data(),qsizetype(value.size()));
  // DirectWrite breaks long Japanese titles between ideographs.
  canvas.drawText(Rect(area),int(align|Qt::AlignTop) | (wrap?Qt::TextWordWrap:Qt::TextSingleLine),text);
}

void Box(QPainter& canvas,ViewRect area,QRgb fill,float radius=0,QRgb border=0,float weight=1) {
  canvas.setBrush(QColor::fromRgb(fill));
  canvas.setPen(border?QPen(QColor::fromRgb(border),weight):QPen(Qt::NoPen));
  canvas.drawRoundedRect(Rect(area),radius,radius);
}
void Outline(QPainter& canvas,ViewRect area,QRgb color,float radius,float weight) {
  canvas.setBrush(Qt::NoBrush);
  canvas.setPen(QPen(QColor::fromRgb(color),weight));
  canvas.drawRoundedRect(Rect(area),radius,radius);
}
void Line(QPainter& canvas,QPointF a,QPointF b,QRgb color,float weight) {
  canvas.setPen(QPen(QColor::fromRgb(color),weight,Qt::SolidLine,Qt::FlatCap));
  canvas.drawLine(a,b);
}
void Dot(QPainter& canvas,QPointF center,float radius,QRgb color) {
  canvas.setPen(Qt::NoPen);
  canvas.setBrush(QColor::fromRgb(color));
  canvas.drawEllipse(center,radius,radius);
}

void Button(QPainter& canvas,const DesktopPalette& colors,ViewRect r,std::wstring_view text,bool play=false,bool disabled=false,bool hovered=false) {
  play=play&&!disabled;
  hovered=hovered&&!disabled;
  const auto fill=play?(hovered?colors.action_hover:colors.action):(disabled?colors.disabled:hovered?colors.hover:colors.card);
  Box(canvas,r,fill,8,play?fill:(hovered?colors.hover_border:colors.border));
  Text(canvas,text,{r.left+6,(r.top+r.bottom-16)/2,r.right-6,r.bottom},12,
       play?colors.action_text:(disabled?colors.disabled_text:colors.secondary),Qt::AlignHCenter);
}

void SdojSwitch(QPainter& canvas,const DesktopPalette& colors,ViewRect r,bool enabled,bool hovered) {
  const auto height=r.bottom-r.top,radius=height/2;
  Box(canvas,r,enabled?(hovered?colors.action_hover:colors.action):(hovered?colors.hover:colors.disabled),radius);
  const float center=r.top+radius;
  Dot(canvas,{enabled?r.right-radius:r.left+radius,center},radius-2.5f,enabled?colors.action_text:colors.muted_text);
  const float font=r.right-r.left>=50?10:9;
  Text(canvas,L"eandis",{r.left+(enabled?4:height),center-font*.61f,r.right-(enabled?height:4),r.bottom},
       font,enabled?colors.action_text:colors.secondary,Qt::AlignHCenter);
}
void ThemeButton(QPainter& canvas,const DesktopPalette& colors,ViewRect r,bool dark,bool hovered) {
  if(hovered)Box(canvas,r,colors.hover,7);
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

void ExternalLinkIcon(QPainter& canvas,const DesktopPalette& colors,ViewRect r,bool hovered) {
  if(hovered)Box(canvas,r,colors.hover,5);
  const auto x=(r.left+r.right)/2,y=(r.top+r.bottom)/2;
  const auto stroke=[&](QPointF a,QPointF b){Line(canvas,a,b,hovered?colors.accent:colors.muted_text,1.3f);};
  stroke({x-5,y-4},{x-5,y+5}); stroke({x-5,y+5},{x+4,y+5}); stroke({x+4,y+5},{x+4,y});
  stroke({x-5,y-4},{x,y-4}); stroke({x-1,y+1},{x+6,y-6}); stroke({x+1,y-6},{x+6,y-6});
  stroke({x+6,y-6},{x+6,y-1});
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
    const auto& artwork=kCoverArtwork.at(index);
    image=LoadImage(artwork.resource,QString::fromUtf8(artwork.file.data(),qsizetype(artwork.file.size())));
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

std::wstring_view RecompProject(const Game& game,bool sdoj_external) {
  if(const auto* arcade=FindArcadeRecomp(game.id))return arcade->project;
  if(game.id=="sdoj" && sdoj_external)return cave::launcher::kSdojRecompProject;
  return {};
}
std::wstring LauncherCaption() {
  static const auto caption=std::wstring(L"EVAC PC LABEL")+L" v"+Wide(cave::launcher::kProductVersion);
  return caption;
}
std::wstring Status(const Inspection& inspection,Language language) {
  const auto T=[&](std::wstring_view key){return Translate(language,key);};
  const auto& state=inspection.state;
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
  if(!game.content.empty()) {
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
    .launch=selected && (external || CanPlay(inspection) || ArcadeNeedsSetup(inspection))
  };
}
// Spelunkomp has its own library, ROM picker and settings. Only show its
// launcher when the player has installed the upstream collection.
void LibraryRenderer::ScanSpelunkomp(const fs::path& root) {
  spelunkomp.clear();
  try {
    auto program=ExternalProgram(root,"external/Spelunkomp/spelunkomp-launcher.exe");
    if(fs::is_regular_file(program))spelunkomp=program;
  } catch(const std::exception&) {} // An unavailable optional folder must not block the library.
}
void LibraryRenderer::OpenSpelunkomp() const {
  if(spelunkomp.empty())return;
  if(!QProcess::startDetached(QString::fromStdString(Utf8(spelunkomp)),{},
       QString::fromStdString(Utf8(spelunkomp.parent_path()))))
    throw std::runtime_error("Cannot open Spelunkomp.");
}

bool DesktopFooterActions::AllowsFocus(int slot) const {
  switch(slot) {
  case 5:return upload_logs;
  case 6:return data;
  case 7:return upload_file;
  case 8:return launch;
  case 9:return big_picture;
  case 13:return controls;
  default:return true;
  }
}
void LibraryRenderer::Card(QPainter& canvas,const std::vector<Row>& rows,
            size_t index,ViewRect rectangle,size_t selected,int hover,bool hidden,
            bool sdoj_external,ExternalHit external_hover) {
    const auto& colors=Colors();
    const auto& game=LauncherCatalogue()[index];const bool soon=game.coming_soon;
    const bool sdoj=game.id=="sdoj" && rows[index].inspection.state!="not_built";
    const auto project=RecompProject(game,sdoj_external);
    const auto project_icon=LayoutProjectIcon(rectangle);
    const bool show_project=!project.empty();
    const bool project_hover=external_hover==ExternalHit{ExternalControl::ProjectIcon,project};
    const auto* arcade=FindArcadeRecomp(game.id);
    const auto subtitle=arcade?std::wstring(arcade->project_name):Wide(game.name);
    const bool missing=cave::launcher::MissingGameData(rows[index].inspection);
    const bool muted=soon||missing||hidden;
    const auto color=muted?colors.muted_card:colors.card;
    Box(canvas,rectangle,color,13);
    const auto border=selected==index?colors.selection:(hover==int(index)?colors.hover_border:colors.border);
    const auto inset=cave::launcher::kCoverInset;
    const ViewRect art{rectangle.left+inset,rectangle.top+inset,rectangle.right-inset,rectangle.bottom-74};
    const auto& bitmap=Image(index,muted);
    const auto& artwork=cave::launcher::kCoverArtwork[index];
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
    const auto title_right=show_project?project_icon.left-4:rectangle.right-12;
    Text(canvas,Wide(game.DisplayName()),{left,rectangle.bottom-64,title_right,rectangle.bottom-27},
        13,muted?colors.muted_text:(selected==index?colors.accent:colors.text),Qt::AlignLeft,true);
    if(show_project)ExternalLinkIcon(canvas,colors,project_icon,project_hover);
    const auto subtitle_top=rectangle.bottom-24;
    const auto switch_bounds=LayoutSdojSwitch(rectangle);
    const auto subtitle_right=sdoj?switch_bounds.left-4:rectangle.right-12;
    Text(canvas,subtitle,{left,subtitle_top,subtitle_right,subtitle_top+14},10,colors.muted_text);
    if(sdoj)SdojSwitch(canvas,colors,switch_bounds,sdoj_external,external_hover.control==ExternalControl::SdojToggle);
    Outline(canvas,rectangle,border,13,selected==index?2.5f:1.f);
  }
void LibraryRenderer::DrawBigPicture(QPainter& canvas, const BigPictureLayout& view,
                      const std::vector<Row>& rows, const cave::launcher::GameLibrary& library,
                      std::wstring_view message, bool busy, bool menu, size_t menu_selection,bool sdoj_external) {
    constexpr QRgb background=0x141520, panel=0x202332, text=0xf7f5ff, secondary=0xbfc1d1, accent=0xcfacff;
    const float scale=view.Scale(), margin=view.Margin();
    canvas.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    Box(canvas,{0,0,view.width,view.height},background);
    const auto fill=[&](ViewRect area,QRgb color,float radius=0){Box(canvas,area,color,radius);};
    const auto outline=[&](ViewRect area,QRgb color,float weight){Outline(canvas,area,color,6*scale,weight*scale);};
    const auto label=[&](std::wstring_view value, ViewRect area, float size, QRgb color,
                         Qt::Alignment align=Qt::AlignLeft, bool wrap=false) {
      Text(canvas,value,area,std::round(size*scale),color,align,wrap);
    };
    const auto desktop=view.DesktopButton();
    fill(desktop,panel,7*scale);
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
      const auto& artwork=cave::launcher::kCoverArtwork[index];
      const auto source=ArtworkSource(bitmap,artwork);
      const auto aspect=(source.right-source.left)/(source.bottom-source.top);
      const auto cover=view.Cover(position,aspect);
      if(cover.bottom<=cover.top)continue;
      const auto padding=view.CoverPadding();
      const ViewRect frame{cover.left-padding,cover.top-padding,cover.right+padding,cover.bottom+padding};
      fill(frame,panel,6*scale);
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
      setup=ArcadeNeedsSetup(inspection);
      auto title=Wide(game.DisplayName());
      if(sdoj && external)title+=L"   ·   SDOJ-Recomp (eandis)";
      if(const auto* arcade=FindArcadeRecomp(game.id)){title+=L"   ·   ";title+=arcade->project_name;}
      label(title,{margin,footer+8*scale,view.width-margin,footer+48*scale},24,text);
      const auto caption=message.empty() ? (external?L"SDOJ-Recomp":std::wstring(Status(inspection,language))) : std::wstring(message);
      label(caption,{margin,footer+46*scale,view.width-margin,footer+78*scale},15,secondary);
    } else {
      label(T(L"没有可显示的游戏"),{margin,footer+11*scale,view.width-margin,footer+54*scale},22,text);
    }
    const float control_top=footer+86*scale;
    const float control_width=(view.width-2*margin)/3;
    auto controls=[&](size_t item,const wchar_t* value) {
      const auto left=margin+item*control_width;
      label(value,{left,control_top,left+control_width,view.height},15,secondary,Qt::AlignHCenter);
    };
    controls(0,T(L"方向键　选择"));
    if(play && !busy)
      controls(1,T(L"A / Enter　启动"));
    else if(setup && !busy)
      controls(1,T(L"A / Enter　安装"));
    controls(2,T(L"B / Esc　返回"));

    if(!menu)return;
    canvas.fillRect(QRectF(0,0,view.width,view.height),QColor(20,21,32,219));
    const std::array actions{T(L"桌面模式"),T(L"退出启动器")};
    for(size_t item=0;item<actions.size();++item) {
      const auto bounds=view.MenuItem(item);
      fill(bounds,panel,7*scale);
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
    canvas.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    const auto margin=layout.margin();
    Box(canvas,{0,0,layout.width,layout.height},colors.background);
    if(logo.isNull())logo=LoadImage(kBrandLogoResource,"evac-logo.png");
    if(dark && dark_logo.isNull()) {
      dark_logo=logo.convertToFormat(QImage::Format_ARGB32_Premultiplied);
      QPainter tint(&dark_logo);
      tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
      tint.fillRect(dark_logo.rect(),QColor::fromRgb(colors.text));
    }
    const auto& brand_image=dark?dark_logo:logo;
    const auto brand=layout.brand();
    const auto scale=std::min((brand.right-brand.left)/logo.width(),(brand.bottom-brand.top)/logo.height());
    canvas.drawImage(QRectF(brand.left,brand.top,logo.width()*scale,logo.height()*scale),brand_image);
    const std::array language_codes{L"CN",L"EN",L"JP"};
    const std::array language_choices{Language::Chinese,Language::English,Language::Japanese};
    for(size_t index=0;index<language_choices.size();++index) {
      const auto rectangle=layout.language_choice(index);
      const bool active=language==language_choices[index];
      const bool focused=focus==10+int(index);
      Text(canvas,language_codes[index],{rectangle.left,rectangle.top+4,rectangle.right,rectangle.bottom},12,
          active?colors.accent:(busy||running?colors.disabled_text:colors.muted_text),Qt::AlignHCenter);
      if(active||focused) {
        Line(canvas,{rectangle.left+11,rectangle.bottom-3},{rectangle.right-11,rectangle.bottom-3},
             active?colors.accent:colors.muted_text,active?2.f:1.f);
      }
      if(index+1<language_choices.size())
        Text(canvas,L"/",{rectangle.right,rectangle.top+4,rectangle.right+10,rectangle.bottom},12,colors.hover_border,Qt::AlignHCenter);
    }
    ThemeButton(canvas,colors,layout.theme_button(),dark,button_hover==kThemeFocus);
    auto hint=layout.theme_hint();
    if(HasSpelunkomp(layout)) {
      auto link=layout.spelunkomp();
      hint.left=link.right+4;
      link.top+=4;
      Text(canvas,L"Spelunkomp ↗",link,12,
           focus==kSpelunkompFocus || button_hover==kSpelunkompFocus?colors.accent:colors.muted_text,Qt::AlignHCenter);
    }
    if((button_hover==kThemeFocus || focus==kThemeFocus) && hint.right>hint.left)
      Text(canvas,T(dark?L"切换到浅色主题":L"切换到深色主题"),hint,11,colors.muted_text,Qt::AlignRight);
    if(library) {
      const auto eye=layout.hidden_games();
      const QPointF center=Rect(eye).center();
      const auto color=library->show_hidden?colors.accent:colors.muted_text;
      canvas.setPen(QPen(QColor::fromRgb(color),1.35));
      canvas.setBrush(Qt::NoBrush);
      canvas.drawEllipse(center,8.,5.);
      Dot(canvas,center,2.2f,color);
      if(!library->show_hidden)Line(canvas,center+QPointF(-8,7),center+QPointF(8,-7),color,1.35f);
    }
    if(update_ready)Dot(canvas,Rect(layout.update_badge()).center(),4.5f,0xb93836);
    {
      const auto r=layout.nickname();
      Box(canvas,r,busy||running?colors.background:colors.card,0,focus==2?colors.selection:colors.border);
      if(preview)Text(canvas,L"Player",{r.left+6,r.top+6,r.right-6,r.bottom},13,colors.text);
    }
    if(preview) {
      Button(canvas,colors,layout.fullscreen(),L"1280 × 720     ▾");
      Button(canvas,colors,layout.save(),T(L"保存"),false,true);
    }
    Text(canvas,T(L"排行榜昵称"),layout.nickname_label(),10,colors.muted_text);
    canvas.save();
    canvas.setClipRect(Rect({0,layout.header()-2,layout.width,layout.footer()}),Qt::IntersectClip);
    for (size_t position=0;position<layout.game_count;++position) {
      const auto index=library?library->visible[position]:position;
      const auto rectangle=layout.card(position);if(rectangle.bottom<layout.header() || rectangle.top>layout.footer())continue;
      if(drag && drag->game==index) {
        Box(canvas,rectangle,colors.hover,13,colors.hover_border);
        continue;
      }
      Card(canvas,rows,index,rectangle,selected,hover,library&&library->Hidden(index),sdoj_external,external_hover);
    }
    if(drag) {
      if(drag->insertion)Box(canvas,*drag->insertion,colors.selection,2);
      const auto r=drag->rectangle;
      canvas.save();
      canvas.setOpacity(.12);
      Box(canvas,{r.left-3,r.top+3,r.right+3,r.bottom+9},colors.text,16);
      canvas.setOpacity(.94);
      Card(canvas,rows,drag->game,r,drag->game,-1,library&&library->Hidden(drag->game),sdoj_external);
      canvas.restore();
    }
    canvas.restore();
    const bool has_games=layout.game_count!=0;
    const auto& inspection=rows[selected].inspection;
    const auto actions=FooterActions(has_games?&LauncherCatalogue()[selected]:nullptr,
                                     inspection,sdoj_external,busy||running,features);
    const bool external=has_games && LauncherCatalogue()[selected].id=="sdoj" && sdoj_external && inspection.state!="not_built";
    const bool setup=has_games && ArcadeNeedsSetup(inspection);
    const auto project=has_games && !busy && !running?
        RecompProject(LauncherCatalogue()[selected],sdoj_external):std::wstring_view{};
    const bool show_project=!project.empty();
    const auto project_link=layout.project_link(project);
    const bool stacked=show_project && project_link.left==margin;
    const float offset=stacked?13.f:0.f;
    Text(canvas,has_games?Wide(LauncherCatalogue()[selected].DisplayName()):T(L"没有显示的游戏"),
        {margin,layout.height-105-offset,layout.play().left-18,layout.height-76-offset},18,colors.text);
    const auto status=running?T(L"请先退出正在运行的游戏"):busy?T(L"正在读取／校验所选游戏…"):
        external?L"SDOJ-Recomp (eandis)":has_games?Status(inspection,language):L"";
    const auto status_right=show_project && !stacked?project_link.left-8:layout.play().left-18;
    Text(canvas,status,{margin,layout.height-80-offset,status_right,layout.height-64-offset},
        11,CanPlay(inspection)?colors.accent:colors.warning);
    if(show_project && project_link.right>project_link.left)
      Text(canvas,project,project_link,11,external_hover.control==ExternalControl::ProjectLink?colors.accent:colors.selection,
          Qt::AlignLeft,false,true);
    Button(canvas,colors,layout.play(),running?T(L"游戏运行中"):setup?T(FindArcadeRecomp(inspection.game)->setup_title):T(L"启动游戏"),true,
        !actions.launch,button_hover==8);
    Button(canvas,colors,layout.data(),T(L"游戏数据…"),false,
        !actions.data,button_hover==6);
    Button(canvas,colors,layout.file_upload(),T(L"上传文件"),false,!actions.upload_file,button_hover==7);
    Button(canvas,colors,layout.controls(),T(L"输入设置"),false,!actions.controls,button_hover==13);
    Button(canvas,colors,layout.config(),T(L"配置文件"),false,false,button_hover==4);
    Button(canvas,colors,layout.logs(),T(L"上传日志"),false,!actions.upload_logs,button_hover==5);
    Button(canvas,colors,layout.big_picture_button(),T(L"大屏模式"),false,!actions.big_picture,button_hover==9);
    if ((focus>=4 && focus<10) || focus==13 || focus==14 || focus==kThemeFocus || (focus==kSpelunkompFocus && HasSpelunkomp(layout)) || (focus==15 && update_ready) ||
        (focus==kProjectLinkFocus && show_project)) {
      const auto rectangle=focus==kProjectLinkFocus?project_link:layout.focus_button(focus);
      Outline(canvas,{rectangle.left-3,rectangle.top-3,rectangle.right+3,rectangle.bottom+3},colors.selection,10,2);
    }
    const auto music_warning=cave::launcher::ArrangeWarning(rows[selected].arrange,language);
    Text(canvas,!busy && !music_warning.empty()?music_warning:busy||running||override_hint.empty()?message:override_hint,
        {margin,layout.height-62,layout.play().left-18,layout.height-46},11,colors.muted_text);
    if (preview) Text(canvas,T(L"视觉预览 · 安装状态为示例"),{margin+200,layout.height-12,layout.width-margin,layout.height},10,colors.muted_text,Qt::AlignRight);
  }
} // namespace cave::launcher
