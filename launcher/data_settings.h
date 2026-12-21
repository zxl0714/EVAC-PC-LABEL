#pragma once
#include "launcher/arcade_recomp.h"
#include "launcher/native_provider.h"
#include "launcher/provider_update.h"
#include "launcher/dialogs.h"
#include "common/settings.h"
#include <QDir>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>
#include <future>
#include <set>

namespace cave::launcher {
inline QString SettingsGameName(const Game& game,Language language) {
  const auto name=language==Language::English?game.name:game.DisplayName();
  return QString::fromUtf8(name.data(),qsizetype(name.size()));
}

class DataSettings final : public QObject {
  enum Kind { Library, GameFolder, Content, Project };
  struct Entry {
    Kind kind;
    const Game* game;
    const Provider* provider;
    std::string section,key;
    QLabel *path,*state;
    QPushButton *reset;
    fs::path shown;
  };
  struct Result {
    fs::path path;
    QString source,check;
    bool custom{};
  };
  QWidget* page;
  fs::path root;
  Language language;
  std::vector<Entry> entries;
  std::map<size_t,IniEdit> edits;
  QTimer timer;
  std::future<Result> pending;
  std::set<size_t> queued;
  size_t active{};
  std::shared_ptr<const Ini> snapshot;
  QString t(const char* zh,const char* en,const char* ja,const char* ko) const {
    return DialogText(language,zh,en,ja,ko);
  }
  static QString Text(const fs::path& path) {
    return QDir::toNativeSeparators(QString::fromStdString(Utf8(path)));
  }
  static Result InspectPath(const fs::path& root,const Ini& ini,Language lang,Kind kind,
                            const Game* game,const Provider* p) {
    auto tr=[lang](const char* zh,const char* en,const char* ja,const char* ko){return DialogText(lang,zh,en,ja,ko);};
    Result r;
    const auto manual=tr("单独指定","Custom","個別指定","개별 지정");
    const auto global=tr("跟随全局","Global","共通","공통");
    const auto local=tr("项目目录","Project folder","プロジェクト内","프로젝트 폴더");
    const auto found=tr("已识别","Detected","検出済み","감지됨");
    const auto missing=tr("未找到","Missing","未検出","없음");
    const auto* base=ini.Get("collection","game_data_root");
    const bool configured=base && !base->text.empty();
    if(kind==Library) {
      r.path=Resolve(root,configured?FromUtf8(base->text):fs::path("game-data"));
      r.custom=configured;
      r.source=configured?manual:tr("默认","Default","既定","기본값");
      r.check=fs::is_directory(r.path)?found:missing;
      return r;
    }
    const auto section="game."+std::string(game->id);
    const auto data=Resolve(root,ini.DataDirectory(*game));
    r.path=data;
    auto* setting=ini.Get(section,"data_dir");
    r.custom=setting && FromUtf8(setting->text).lexically_normal()!=FromUtf8(game->data_dir);
    r.source=r.custom?manual:global;
    if(kind==Content) {
      setting=ini.Get(section,"dlc_dir");
      auto dir=ini.ContentDirectory(*game,data);
      r.custom=setting && QString::fromStdString(setting->text).toLower()!="auto";
      r.source=r.custom?manual:tr("跟随游戏","Game folder","ゲームに従う","게임 폴더");
      r.path=dir.empty()?fs::path{}:Resolve(root,dir);
      r.check=missing;
      if(!dir.empty())for(auto& item:InspectContent(*game,r.path,CheckLevel::Quick))
        if(item.state==DataState::Verified || item.state==DataState::Unverified){r.check=found;break;}
      return r;
    }
    if(kind==Project) {
      const auto custom=ProviderDataOverride(*p,root,ini);
      r.custom=!custom.empty();
      const auto program=ExternalProgram(root,p->Program(kProviderTarget));
      const auto programFolder=program.parent_path();
      if(p->adapter==Adapter::Sdoj) {
        r.path=custom;
        if(r.path.empty() && fs::is_regular_file(data/"default.xex")) {
          auto disc=InspectData(*game,root,data,CheckLevel::Quick);
          if(game->title_update && disc.variant==game->title_update->id &&
             (disc.data_state==DataState::Unverified || disc.data_state==DataState::Verified))r.path=data;
        }
        if(r.path.empty()) {
          r.path=programFolder/"game_data";
          if(!fs::is_regular_file(r.path/"default.xex")) {
            auto other=OtherCollectionData(*p,root,ini);
            if(!other.empty())r.path=other;
          }
        }
      } else {
        const auto plan=LocateNativeData(*p,root,program,data,false,&ini);
        r.path=plan.data;
        if(plan.extractIso)r.check=tr("首次启动解包","Extract on first run","初回起動時に展開","첫 실행 시 압축 해제");
      }
      r.source=r.custom?manual:r.path==data?tr("共享游戏数据","Shared","ゲームと共有","게임과 공유"):
               Within(r.path,programFolder)?local:global;
      const auto* edition=nativeRegistry.Find(p->edition);
      if(r.check.isEmpty())r.check=fs::is_regular_file(r.path/(edition?edition->marker:"default.xex"))?found:missing;
      return r;
    }
    if(auto* arcade=FindArcadeRecomp(game->id)) {
      const auto zip=FindArcadeZip(game->id,data);
      if(!zip.empty())r.check=found;
      else if(InspectArcadeRecomp(*arcade,root,data).data_state==DataState::Unverified) {
        r.path=ArcadeExecutable(*arcade,root).parent_path();
        r.source=local;r.check=found;
      } else r.check=missing;
      return r;
    }
    if(auto* edition=nativeRegistry.Find(game->id)) {
      r.check=fs::is_regular_file(data/edition->marker)?found:missing;
      return r;
    }
    const auto scan=InspectData(*game,root,data,CheckLevel::Quick);
    switch(scan.data_state) {
      case DataState::Verified:case DataState::Unverified:r.check=found;break;
      case DataState::Missing:r.check=missing;break;
      case DataState::Incomplete:r.check=tr("数据不完整","Incomplete","不足あり","불완전");break;
      case DataState::Nested:r.check=tr("请选择子目录","Select a subfolder","サブフォルダーを選択","하위 폴더를 선택하세요");break;
      case DataState::RawDisc:r.check=tr("待导入","Import required","要インポート","가져오기 필요");break;
      default:r.check=tr("不兼容或无效","Incompatible or invalid","非対応または無効","호환되지 않거나 잘못됨");break;
    }
    return r;
  }
  void Poll() {
    using namespace std::chrono_literals;
    if(pending.valid()) {
      if(pending.wait_for(0ms)!=std::future_status::ready)return;
      auto r=pending.get();
      // Ignore stale results if a new path was selected during this check.
      if(!queued.contains(active)) {
        auto& e=entries[active];
        e.shown=r.path;
        e.path->setText(r.path.empty()?QStringLiteral("—"):Text(r.path));
        e.path->setToolTip(e.path->text());
        e.state->setText((edits.contains(active)?t("待保存  ·  ","Pending  ·  ","未保存  ·  ","저장 안 됨  ·  "):QString())+r.source+"  ·  "+r.check);
        e.reset->setEnabled(r.custom);
      }
    }
    if(queued.empty()){timer.stop();return;}
    active=*queued.begin();
    queued.erase(queued.begin());
    const auto& e=entries[active];
    // The worker owns no widgets and only reads the immutable catalogue.
    auto work=std::make_shared<std::packaged_task<Result()>>(
      [base=root,lang=language,cfg=snapshot,kind=e.kind,game=e.game,p=e.provider]{
        try {return InspectPath(base,*cfg,lang,kind,game,p);}
        catch(const std::exception& error){return Result{{},"!",QString::fromUtf8(error.what()),true};}
      });
    pending=work->get_future();
    QThreadPool::globalInstance()->start([work]{(*work)();});
  }
  void Pick(size_t i,QPushButton* anchor) {
    auto& e=entries[i];
    QStringList filters;
    auto title=t("选择数据目录","Select data folder","データフォルダーを選択","데이터 폴더 선택");
    if(e.kind==GameFolder && (e.game->backend=="ps2" || e.game->backend=="arcade")) {
      QMenu menu(anchor);
      auto* folder=menu.addAction(title);
      const bool ps2=e.game->backend=="ps2";
      auto* file=menu.addAction(ps2?t("选择光盘镜像…","Select disc image…","ディスクイメージを選択…","디스크 이미지 선택…"):
                                    t("选择 ROM…","Select ROM…","ROM を選択…","ROM 선택…"));
      auto* choice=menu.exec(anchor->mapToGlobal(QPoint(0,anchor->height())));
      if(!choice)return;
      if(choice!=folder) {
        title=file->text();
        filters=ps2?QStringList{"*.iso","*.chd","*.ISO","*.CHD"}:QStringList{"*.zip","*.ZIP"};
      }
    }
    auto start=e.shown.empty()?root:e.shown;
    FilePicker picker(page,language,page->styleSheet(),title,filters.isEmpty()?FilePicker::Folder:FilePicker::File,Text(start),filters);
    if(picker.exec()!=QDialog::Accepted || picker.selectedFiles().empty())return;
    auto path=fs::canonical(FromUtf8(picker.selectedFiles().front().toStdString()));
    if(e.kind==Library) {
      if(fs::is_directory(path/"game-data"))path/="game-data";
      else if(path.filename()!="game-data") {
        bool collection=false;
        for(auto& game:LauncherCatalogue())if(fs::is_directory(path/FromUtf8(game.data_dir).filename())){collection=true;break;}
        if(!collection)throw std::runtime_error(t("请选择 EVAC 根目录或包含各游戏子目录的 game-data 文件夹。",
            "Select the EVAC root or a game-data folder containing game subfolders.",
            "EVAC のルートまたは各ゲームを含む game-data を選択してください。","EVAC 루트 또는 각 게임 하위 폴더가 들어 있는 game-data 폴더를 선택하세요.").toStdString());
      }
    } else {
      if(e.kind==GameFolder && e.game->backend=="arcade" && !filters.isEmpty() && !IsArcadeRomFile(e.game->id,path))
        throw std::runtime_error("Invalid ROM filename");
      ValidateOutputs(Paths(root,e.game->id,path));
    }
    edits[i]={e.section,e.key,Utf8(path)};
    Refresh(i);
  }
  void Add(QVBoxLayout* panel,Kind kind,const Game* game,const Provider* provider,QString name) {
    const auto i=entries.size();
    const bool fixed=kind==Project && provider->adapter==Adapter::Native && !provider->acceptsDataRoot;
    const auto section=kind==Library?"collection":kind==Project?ProviderSection(*provider):"game."+std::string(game->id);
    const auto key=kind==Library?"game_data_root":kind==Content?"dlc_dir":"data_dir";
    auto* bar=new QHBoxLayout;
    panel->addLayout(bar);
    auto* title=new QLabel(name);
    title->setTextFormat(Qt::PlainText);
    title->setObjectName("group");title->setWordWrap(true);
    bar->addWidget(title,1);
    auto* state=new QLabel;
    state->setTextFormat(Qt::PlainText);state->setWordWrap(true);state->setObjectName("hint");
    bar->addWidget(state);
    auto* pick=new QPushButton(t("选择…","Choose…","選択…","선택…"));
    auto* reset=new QPushButton(t("重置","Reset","リセット","초기화"));
    const auto token=QString::fromStdString(section+"."+key);
    state->setObjectName("status."+token);
    pick->setObjectName("choose."+token);reset->setObjectName("reset."+token);
    // Let the panel show its children. Showing an unparented button creates a window.
    for(auto* b:{pick,reset}) {
      b->setAutoDefault(false);
      bar->addWidget(b);
      if(fixed)b->hide();
    }
    if(fixed)bar->addWidget(new QLabel(t("固定目录","Fixed path","固定","고정 경로")));
    auto* path=new QLabel;
    path->setTextFormat(Qt::PlainText);path->setWordWrap(true);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
    path->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    path->setObjectName("path."+token);
    panel->addWidget(path);
    auto* line=new QWidget;line->setObjectName("divider");line->setFixedHeight(1);panel->addWidget(line);
    entries.push_back({kind,game,provider,section,key,path,state,reset,{}});
    connect(pick,&QPushButton::clicked,this,[this,i,pick]{
      try {Pick(i,pick);}
      catch(const std::exception& ex){entries[i].state->setText(QString::fromUtf8(ex.what()));}
    });
    connect(reset,&QPushButton::clicked,this,[this,i]{
      auto& e=entries[i];
      edits[i]={e.section,e.key,{},true};
      Refresh(i);
    });
  }
public:
  DataSettings(QWidget* parent,QVBoxLayout* panel,const fs::path& base,Language lang)
      :QObject(parent),page(parent),root(base),language(lang) {
    connect(&timer,&QTimer::timeout,this,&DataSettings::Poll);
    panel->setSpacing(10);
    auto* hint=new QLabel(t(
        "选择 EVAC 根目录或 game-data 文件夹。单独指定的路径优先，重置后自动查找。保存设置后生效。",
        "Choose an EVAC root or game-data folder. Custom paths take priority. Reset restores automatic detection. Save to apply.",
        "EVAC ルートまたは game-data を選択。個別指定が優先されます。リセットで自動検出に戻り、保存すると反映されます。","EVAC 루트 또는 game-data 폴더를 선택하세요. 개별 지정 경로가 우선합니다. 초기화하면 자동 감지로 돌아갑니다. 저장해야 적용됩니다."));
    hint->setWordWrap(true);hint->setObjectName("hint");panel->addWidget(hint);
    Add(panel,Library,nullptr,nullptr,t("全局游戏数据目录","Game data root","共通データフォルダー","게임 데이터 루트"));
    for(auto& game:LauncherCatalogue()) {
      if(game.coming_soon)continue;
      const auto name=SettingsGameName(game,language);
      QString platform=game.backend=="xbox360"?"Xbox 360":game.backend=="ps2"?"PS2":game.backend=="ps4"?"PS4":
                       game.backend=="arcade"?"Arcade":QString::fromStdString(std::string(game.id));
      const auto edition=name+"  ·  "+platform;
      Add(panel,GameFolder,&game,nullptr,edition);
      if(!game.content.empty())Add(panel,Content,&game,nullptr,name+"  ·  DLC");
      for(auto* p:GameProviders(game.id))if(p->adapter!=Adapter::Arcade)
        Add(panel,Project,&game,p,QString::fromStdString(p->repository));
    }
    panel->addStretch();
  }
  void Refresh(size_t changed=0) {
    std::vector<IniEdit> changes;
    Append(changes);
    try {
      snapshot=std::make_shared<Ini>(Ini::Parse(EditIni(Ini::ReadText(ConfigPath(root)),changes)));
    } catch(const std::exception& ex) {
      entries[changed].state->setText(QString::fromUtf8(ex.what()));
      return;
    }
    const auto& source=entries[changed];
    for(size_t i=0;i<entries.size();++i) {
      if(changed && i!=changed && !(source.kind==GameFolder && source.game==entries[i].game))continue;
      queued.insert(i);
      entries[i].state->setText(t("检查中…","Checking…","確認中…","확인 중…"));
      entries[i].reset->setEnabled(false);
    }
    if(!timer.isActive())timer.start(25);
    Poll();
  }
  void Append(std::vector<IniEdit>& changes) const {
    for(const auto& [_,value]:edits)changes.push_back(value);
  }
  bool Changed() const {return !edits.empty();}
};
}  // namespace cave::launcher
