#pragma once
#include "launcher/library_layout.h"
#include "launcher/big_picture.h"
#include "launcher/arrange_status.h"
#include "launcher/data_state.h"
#include "launcher/desktop_palette.h"
#include <QImage>
#include <QPainter>

namespace cave::launcher {
constexpr int kProjectLinkFocus=16;
enum class ExternalControl { None, SdojToggle, ProjectIcon, ProjectLink };
struct ExternalHit {
  ExternalControl control{};
  std::wstring_view url{};
  bool operator==(const ExternalHit&) const = default;
};
struct Row { Inspection inspection; daioujou::ArrangeStatus arrange; };
std::wstring_view RecompProject(const Game& game,bool sdoj_external);
std::wstring Status(const Inspection& inspection,Language language);
bool CanPlay(const Inspection& inspection);
std::wstring GameDataDetails(const fs::path& root,const Game& game,const Row& row,Language language);
std::wstring NicknameDisplayDetails(const Ini& ini,std::string_view nickname,const fs::path& root,Language language);
bool ArcadeNeedsSetup(const Inspection& inspection);
std::wstring LauncherCaption();
size_t MoveDesktopCard(const Layout& layout,size_t current,MenuKey key);

struct LauncherFeatures {
  bool controls=true;
  bool uploads=true;
};

struct DesktopFooterActions {
  bool data, upload_file, controls, upload_logs, big_picture, launch;
  bool AllowsFocus(int slot) const;
};
DesktopFooterActions FooterActions(const Game* game,const Inspection& inspection,bool sdoj_external,
                                  bool occupied,LauncherFeatures features={});

class LibraryRenderer {
 public:
  explicit LibraryRenderer(const Language& language,LauncherFeatures features={}):language(language),features(features) {}
  void SetDesktopTheme(const Ini& ini) { dark=DarkDesktop(ini); }
  void ScanSpelunkomp(const fs::path& root);
  bool HasSpelunkomp(const Layout& layout) const {
    return !spelunkomp.empty() && layout.spelunkomp().right<=layout.update_badge().left;
  }
  void OpenSpelunkomp() const;
  bool IsDark() const { return dark; }
  const DesktopPalette& Colors() const {return dark?kDarkDesktop:kLightDesktop;}
  void Draw(QPainter& canvas,const Layout& layout,const std::vector<Row>& rows,size_t selected,int hover,bool busy,
            std::wstring_view message,std::string_view running_game={},bool preview=false,int focus=0,
            std::wstring_view override_hint={},const GameLibrary* library=nullptr,bool update_ready=false,
            const CardDrag* drag=nullptr,int button_hover=-1,bool sdoj_external=false,ExternalHit external_hover={});
  void DrawBigPicture(QPainter& canvas,const BigPictureLayout& view,const std::vector<Row>& rows,const GameLibrary& library,
                      std::wstring_view message,bool busy,bool menu,size_t menu_selection,bool sdoj_external=false);
  const QImage& Image(size_t index,bool grey);
 private:
  const Language& language;
  LauncherFeatures features;
  const wchar_t* T(std::wstring_view key) const {return Translate(language,key);}
  bool dark=false;
  fs::path spelunkomp;
  QImage logo, dark_logo;
  std::vector<QImage> covers{LauncherCatalogue().size()}, grey_covers{LauncherCatalogue().size()};
  void Card(QPainter& canvas,const std::vector<Row>& rows,size_t index,ViewRect rectangle,size_t selected,int hover,
            bool hidden,bool sdoj_external,ExternalHit external_hover={});
};
}
