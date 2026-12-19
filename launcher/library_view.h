#pragma once
#include "launcher/library_layout.h"
#include "provider_update.h"
#include "launcher/big_picture.h"
#include "launcher/arrange_status.h"
#include "launcher/data_state.h"
#include "launcher/desktop_palette.h"
#include <QDialog>
#include <QImage>
#include <QPainter>

namespace cave::launcher {
constexpr int kProjectLinkFocus=16;
enum class ExternalControl { None, Details, ProjectIcon, ProjectLink };
struct ExternalHit {
  ExternalControl control{};
  std::wstring_view url{};
  size_t game{};
  bool operator==(const ExternalHit&) const = default;
};
struct Row { Inspection inspection; daioujou::ArrangeStatus arrange; const Provider* provider{}; bool configuredProvider{}; };
const Provider* ActiveProvider(const Game& game,const Row& row,bool eandis);
struct VersionAction {
  const Provider* provider{};
  std::wstring label;
  bool checked{},install{};
};
std::wstring_view CardProject(const Game& game,const Row& row,bool eandis);
ExternalHit CardControlAt(size_t index,const Row& row,bool eandis,ViewRect card,float x,float y);
std::wstring VersionName(const Game& game,const Row& row,bool eandis);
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

QImage LabelInk(const QFont& font,const QString& text,QRgb color);
QString ScrollBarStyle(const DesktopPalette& palette);
QFont LauncherFont(Language language);
void ApplyLauncherFont(Language language);

class LibraryRenderer {
 public:
  explicit LibraryRenderer(const Language& language,LauncherFeatures features={}):language(language),features(features) {}
  ProviderUpdates providers;
  std::vector<VersionAction> VersionActions(const Game& game,const Row& row,bool eandis) const;
  std::optional<VersionAction> GamePage(QWidget* parent,quintptr nativeOwner,size_t index,const Row& row,bool eandis,bool big=false);
  enum class SettingsResult { Back, Saved, Data, Config };
  SettingsResult SettingsPage(QWidget* parent,quintptr nativeOwner,const fs::path& root,size_t index,bool external,QString failure={});
  QString SettingsStyle() const;
  int LanguageMenu(QPoint bottomRight) const;
  QDialog* pageView{};
  void PageInput(MenuKey key);
  bool CopyGuideSelection() const;
  void SetDesktopTheme(const Ini& ini) { dark=DarkDesktop(ini); }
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
  QImage logo, dark_logo;
  std::vector<QImage> covers{LauncherCatalogue().size()}, grey_covers{LauncherCatalogue().size()};
  void Card(QPainter& canvas,const std::vector<Row>& rows,size_t index,ViewRect rectangle,size_t selected,int hover,
            bool hidden,bool sdoj_external,ExternalHit external_hover={});
};
}
