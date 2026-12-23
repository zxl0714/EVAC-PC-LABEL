#include "rankings.h"
#ifdef _WIN32
#include "launcher/sdoj_playback.h"
#endif
#include <QProcess>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <array>
#include "provider_registry.h"
#include "common/community/sdk/client.h"
#include "common/settings.h"
#include "common/paths.h"
#include <QTabBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QDir>
#include <QPointer>
#include <QApplication>
#include "common/community/replay_encoding.h"
#include <QDesktopServices>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>
#include <future>
#include <thread>

namespace cave::launcher {
namespace {
using evac::Json;
QString Text(const Json& data,const char* key) {
  return QString::fromStdString(data.value(key,"")).replace('_',' ');
}
// Native view IDs are not sequential. Keep these in sync with COMMUNITY_INTEGRATION.md.
// Futari and Ketsui use edition / sub-board / ship. Other games use mode / ship /
// period, doll or style. Separate rule partitions always stay distinct.
using Filters=std::array<QString,4>;
Filters BoardFilters(const std::string& game,const Json& item) {
  if(item.contains("id")) {
    auto mode=Text(item,"mode"),ship=Text(item,"ship"),doll=Text(item,"doll");
    if(mode.isEmpty())mode=QString::number(item.at("id").get<int>());
    if(ship=="all")ship="All";
    if(game=="ketsui") {
      if(ship=="type a")ship="Type A";
      if(ship=="type b")ship="Type B";
      // Arcade always submits to the overall board. Second-loop runs
      // additionally submit to the board selected by getRoundAndRoundType.
      const int base=item.at("id").get<int>()/10;
      if(base>=0 && base<=2) {
        static const char* groups[]={"Overall","Omote","Ura"};
        return {"Arcade",groups[base],ship,{}};
      }
      return {mode,{},ship,{}};
    }
    if(doll=="all" && ship=="All")doll.clear();
    return {mode,ship,doll,{}};
  }
  int id=item.at("view");
  if(game=="futari" && id>=100 && id<900 && id%100<30 && id%10<5) {
    static const char* modes[]={"","1.5 Arcade","1.5 Xbox 360","Arrange","Novice","BL Arcade","BL Xbox 360","1.01 Arcade","1.01 Xbox 360"};
    static const char* ships[]={"All","Reco Normal","Palm Normal","Reco Abnormal","Palm Abnormal"};
    const bool black=id/100==5 || id/100==6;
    const auto level=id/10%10;
    QString ship=ships[id%10];
    return {modes[id/100],level==0?"Original":level==1?"Maniac":black?"God":"Ultra",
            black?ship.section(' ',0,0):ship,{}};
  }
  if(game=="espgaluda2") {
    static const int ids[][12]={{24,25,26,27,32,28,29,30,31,33,34,35},{1,10,11,12,13,14,15,16,17,18,19,2},
        {20,21,3,4,48,5,6,7,8,9,22,23},{73,37,38,39,40,41,42,43,44,45,46,47},{61,62,63,64,65,66,67,68,69,70,71,72},
        {49,50,51,52,53,54,55,56,57,58,59,60},{36,74,75,76,77,78,79,80,81,82,83,84}};
    static const char* modes[]={"Xbox 360","Arcade","Arrange","Black Label","Omake!","Xbox 360 Novice","BL Novice"};
    static const char* periods[]={"All-time","Monthly","Weekly"};
    static const char* ships[]={"All","Ageha","Tateha","Asagi"};
    for(int m=0;m<7;++m)for(int i=0;i<12;++i)if(ids[m][i]==id)
      return {modes[m],(m==3||m==6)&&i%4==3?"Seseri":ships[i%4],periods[i/4],{}};
  }
  if(game=="sdoj") {
    static const int ids[][3]={{2,7,11},{3,9,12},{4,10,13},{85,86,87},{14,17,20},{15,18,21},{16,19,22},{88,89,90},
        {35,38,41},{36,39,42},{37,40,43},{91,92,93},{23,24,25}};
    static const char* modes[]={"Arcade HD","Novice","Ver.1.5","Xbox 360"};
    static const char* ships[]={"Type A","Type B","Type C","Saya"};
    static const char* style[]={"Shot","Laser","Expert"};
    for(int i=0;i<13;++i)for(int j=0;j<3;++j)if(ids[i][j]==id)
      return {modes[i/4],ships[i==12?3:i%4],style[j],{}};
  }
  if(game=="guwange" && id>=1 && id<=12) {
    static const char* modes[]={"Arcade","Blue","Arrange"};
    static const char* ships[]={"All","Shishin","Kosame","Gensuke"};
    return {modes[(id-1)/4],ships[(id-1)%4],{},{}};
  }
  auto mode=Text(item,"mode");
  return {mode.isEmpty()?QString::number(id):mode,Text(item,"ship"),Text(item,"variant"),{}};
}

class Rankings final:public QFrame {
  const fs::path root;
  const std::string game;
  const Provider* profile{};
  const bool playbackSelected;
  const Language lang;
  QVBoxLayout* panel=new QVBoxLayout(this);
  struct Board {
    int id;
    Filters filters;
    QString key() const {return QString::number(id)+"/"+filters[3];}
    QString title() const {
      QStringList parts;
      for(int i=0;i<4;++i)if(!filters[i].isEmpty() && !(i==3 && filters[i]=="standard"))parts<<filters[i];
      return parts.join(" / ");
    }
  };
  QList<Board> boards;
  std::array<QTabBar*,4> tabs{};
  QSettings* state;
  int selected=-1;
  int onlineStart=1,localStart=1;
  bool pendingFilter=false;
  int ShipLevel() const {return game=="futari" || game=="ketsui"?2:1;}
  void Remember(const QString& key,const QVariant& value) {
    if(state)state->setValue(key,value);
  }
  void Select(int changed,int position) {
    if(boards.isEmpty())return;
    auto wanted=boards[selected].filters;
    if(changed>=0)wanted[changed]=tabs[changed]->tabData(tabs[changed]->currentIndex()).toString();
    QList<int> candidates;
    for(int i=0;i<boards.size();++i)candidates<<i;
    for(int level=0;level<4;++level) {
      auto* bar=tabs[level];
      QStringList values;
      for(int i:candidates) {
        const auto& value=boards[i].filters[level];
        if(!values.contains(value))values<<value;
      }
      const auto preferred=level==ShipLevel()?QStringLiteral("All"):level==3?QStringLiteral("standard"):QString();
      if(values.removeOne(preferred))values.prepend(preferred);
      if(!values.contains(wanted[level]))wanted[level]=values.front();
      if(level>changed) {
        QSignalBlocker block(bar);
        while(bar->count())bar->removeTab(0);
        for(const auto& value:values) {
          auto label=value.isEmpty()?QStringLiteral("All"):value;
          if(game=="ketsui" && level==1) {
            if(value=="Overall")label=tr3("总榜","Overall","総合","종합");
            if(value=="Omote")label=tr3("表二周","Omote · Loop 2","表2周目","표 2주차");
            if(value=="Ura")label=tr3("里二周","Ura · Loop 2","裏2周目","이면 2주차");
          }
          if(level==3 && label.size()>22)label=label.left(18)+QStringLiteral("…");
          const auto n=bar->addTab(label.replace("&","&&"));
          bar->setTabData(n,value);
          bar->setTabToolTip(n,(level==3?value:label).toHtmlEscaped());
        }
        bar->setCurrentIndex(int(values.indexOf(wanted[level])));
        bar->setVisible(level==0 || values.size()>1 || (!wanted[level].isEmpty() &&
                        (level<3 || wanted[level]!="standard")));
      }
      candidates.removeIf([&](int i){return boards[i].filters[level]!=wanted[level];});
    }
    selected=candidates.first();
    Remember("board",boards[selected].key());
    // Keep the tabs responsive while a request is in flight. Only fetch the
    // newest selection and never display a response for a previous filter.
    if(timer.isActive()) {
      pendingFilter=true;
      onlineStart=1;
      Remember("onlineStart",1);
      return;
    }
    Load(position);
  }
  QLabel* status=new QLabel;
  QGridLayout* rows=new QGridLayout;
  QPushButton *retry,*folder,*prev,*next,*local;
  std::future<Json> work;
  QTimer timer;
  int start=1;
  static constexpr int pageSize=15;
  QString tr3(const char* zh,const char* en,const char* ja,const char* ko) const {
    return QString::fromUtf8(lang==Language::Chinese?zh:lang==Language::Japanese?ja:lang==Language::Korean?ko:en);
  }
  fs::path Directory() const {
    const auto path=DataChild(root,"user-data/replays/"+game);
    if(path!=root/"user-data"/"replays"/game)throw std::runtime_error("Redirected replay directory");
    return path;
  }
  QPushButton* Button(QString title) {
    auto* b=new QPushButton(title);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    return b;
  }
  void Clear() {
    while(rows->count()) {
      auto* item=rows->takeAt(0);
      if(auto* w=item->widget()){w->hide();w->deleteLater();}
      delete item;
    }
    prev->setEnabled(false);
    next->setEnabled(false);
  }
  void Failed(const std::exception& e) {
    status->setText(tr3("操作失败，请重试。","Failed. Please retry. ","失敗しました。再試行してください。","실패했습니다. 다시 시도해 주세요. ")+QString::fromUtf8(e.what()).left(120));
  }
  template<class Worker,class Done> void Run(Worker worker,Done done,bool filtering=false) {
    if(timer.isActive())return;
    try {
      const auto settings=ResolveSharedSettings(Ini::Load(ConfigPath(root)));
      if(!settings.community_enabled) {
        status->setText(tr3("社区服务已关闭，请在设置中开启。","Enable community services in settings.","設定でコミュニティ機能を有効にしてください。","설정에서 커뮤니티 기능을 켜 주세요."));
        return;
      }
      std::packaged_task<Json()> task([client=evac::Client(settings.endpoint,game,profile?profile->protocol:"",profile?profile->replayFormat:""),worker]{return worker(client);});
      work=task.get_future();
      // Worker only owns values. Closing the page discards its future without waiting.
      std::thread(std::move(task)).detach();
      status->setText(tr3("正在加载…","Loading…","読み込み中…","불러오는 중…"));
      QPointer<QWidget> focus=focusWidget();
      if(filtering) {
        local->setEnabled(false);
        retry->setEnabled(false);
      } else setEnabled(false);
      timer.disconnect();
      connect(&timer,&QTimer::timeout,this,[this,done,focus,filtering] {
        if(work.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        timer.stop();
        if(filtering) {
          local->setEnabled(true);
          retry->setEnabled(true);
          if(pendingFilter) {
            pendingFilter=false;
            Load(1);
            return;
          }
        } else setEnabled(true);
        if(focus && isVisible() && isActiveWindow() && !QApplication::activePopupWidget() &&
           !QApplication::focusWidget())focus->setFocus();
        try {done(work.get());}catch(const std::exception& e){Failed(e);}
      });
      timer.start(60);
    }catch(const std::exception& e){Failed(e);}
  }
  bool Playable(int board,const std::string& format) const {
    if(profile)return profile->playback && profile->replayFormat==format &&
                      profile->builds.contains(kProviderTarget);
#ifdef _WIN32
    return game=="sdoj" && SdojPlaybackBoard(board) && format==evac::Client::ReplayFormat(game);
#else
    (void)board;
    return false;
#endif
  }
  QPushButton* PlayButton() {
    auto* play=Button(tr3("播放","Play","再生","재생"));
    play->setObjectName("playReplay");
    if(!playbackSelected) {
      play->setEnabled(false);
      play->setToolTip(profile
          ?tr3("请先选用支持此录像的版本","Select the compatible version first","対応する版を選択してください","먼저 호환되는 버전을 선택하세요")
          :tr3("请在「运行版本」中选用 EVAC 后播放","Select EVAC under Run with to play this replay.",
               "「実行バージョン」で EVAC を選択すると再生できます。","이 리플레이를 재생하려면 \"실행 버전\"에서 EVAC를 선택하세요."));
    }
    return play;
  }
  void Play(const QString& filename) {
    if(profile) {
      try {
        if(!profile->playback)return;
        const auto cfg=Ini::Load(ConfigPath(root));
        auto* active=NativeChoice(nativeRegistry.providers,cfg,profile->edition,nativeRegistry.Find(profile->edition)!=nullptr);
        if(!active || active->id!=profile->id) {
          status->setText(tr3("请先选用支持此录像的版本","Select the compatible version first","対応する版を選択してください","먼저 호환되는 버전을 선택하세요"));
          return;
        }
        QTemporaryDir ticket(QString::fromStdString(Utf8(Directory()/"watch-XXXXXX")));
        if(!ticket.isValid())throw std::runtime_error("Cannot create playback request");
        const auto path=ticket.path();
        const auto request=QString::fromStdString(profile->id)+":"+QFileInfo(path).fileName()+":"+filename;
        if(!QProcess::startDetached(QCoreApplication::applicationFilePath(),
                {"--game",QString::fromStdString(profile->edition),"--watch",request},QString::fromStdString(Utf8(root))))
          throw std::runtime_error("Cannot start replay player");
        ticket.setAutoRemove(false);
        status->setText(tr3("等待游戏接收录像…","Waiting for game…","ゲームの応答を待っています…","게임 응답을 기다리는 중…"));
        auto* poll=new QTimer(qApp);
        QElapsedTimer elapsed;
        elapsed.start();
        connect(poll,&QTimer::timeout,poll,[poll,path,elapsed,view=QPointer<Rankings>(this)] {
          const bool ok=QFileInfo(path+"/accepted").isDir();
          const bool failed=QFileInfo(path+"/rejected").isDir();
          if(!ok && !failed && elapsed.elapsed()<60000)return;
          if(view)view->status->setText(ok?view->tr3("游戏已接收录像","Replay accepted","リプレイを受け付けました","게임이 리플레이를 받았습니다"):
              failed?view->tr3("游戏拒绝了录像","Replay rejected","再生できません","게임이 리플레이를 거부했습니다"):
                     view->tr3("未收到播放确认","Playback not confirmed","応答がありません","재생 확인을 받지 못했습니다"));
          if(ok || failed)QDir().rmdir(path+(ok?"/accepted":"/rejected"));
          QDir().rmdir(path);
          poll->deleteLater();
        });
        poll->start(300);
      }catch(const std::exception& e){Failed(e);}
      return;
    }
#ifdef _WIN32
    if(!QProcess::startDetached(QCoreApplication::applicationFilePath(),{"--game","sdoj","--watch",filename},
                                QString::fromStdWString(root.native())))
      status->setText(tr3("无法启动回放","Could not launch replay","再生を開始できません","리플레이를 시작할 수 없습니다"));
    else status->setText(tr3("正在进入回放，请保持游戏窗口在前台。","Starting replay. Keep the game focused.","再生準備中。ゲームを前面にしてください。","리플레이를 시작합니다. 게임 창을 앞에 둔 상태로 유지하세요."));
#else
    (void)filename;
#endif
  }
  void Download(Json row,QPushButton* b,bool play=false) {
    Run([row](const evac::Client& api){return Json::binary(api.DownloadReplay(row));},
        [this,row,b,play](const Json& result) {
      const bool ps4=row.contains("entry_id");
      const auto id=row.at(ps4?"entry_id":"replay_id").get<std::string>();
      const auto format=(ps4?row.at("replay"):row).at(ps4?"format":"replay_format").get<std::string>();
      auto dir=Directory();
      fs::create_directories(dir);
      const auto filename=format+"-"+id+".replay";
      const auto target=dir/filename;
      if(DataChild(dir,filename)!=target || IsLinkedPath(target))throw std::runtime_error("Invalid replay path");
      QSaveFile output(QString::fromStdString(Utf8(target)));
      auto& bytes=result.get_binary();
      auto n=qint64(bytes.size());
      if(!output.open(QIODevice::WriteOnly) || output.write(reinterpret_cast<const char*>(bytes.data()),n)!=n ||
         !output.commit())throw std::runtime_error(output.errorString().toStdString());
      const Json info={{"game",game},{"format",format},{"id",id},{"build",row.value("build","")},
                       {"rules",boards[selected].filters[3].toStdString()},{"boardId",boards[selected].id},{"board",boards[selected].title().toStdString()},{"nickname",row.at("nickname")},
                       {"score",Score(row)},{"ship",Ship(row).toStdString()},{"stage",Stage(row).toStdString()},
                       {"size",bytes.size()},{"sha256",community::ReplaySha256(bytes)}};
      const auto metadata=info.dump();
      auto sidecar=target;
      sidecar+=".json";
      QSaveFile index(QString::fromStdString(Utf8(sidecar)));
      if(IsLinkedPath(sidecar) || !index.open(QIODevice::WriteOnly) ||
         index.write(metadata.data(),qint64(metadata.size()))!=qint64(metadata.size()) || !index.commit())
        throw std::runtime_error("Replay saved, metadata unavailable");
      b->setText(tr3("已下载","Saved","保存済み","저장됨"));
      b->setEnabled(false);
      folder->setEnabled(true);
      status->setText(tr3("已保存到 ","Saved to ","保存先 ","저장 위치 ")+QString::fromStdString("user-data/replays/"+game+"/"));
      status->setToolTip(QString::fromStdString(filename));
      if(play)Play(QString::fromStdString(filename));
    });
  }
  std::string Score(const Json& row) const {
    auto score=row.at("score").get<std::string>();
    if(game=="daioujou" && boards[selected].id!=99 && score!="0")score+="0";
    return score;
  }
  void LocalPage(int position) {
    Clear();
    start=localStart=position;
    Remember("localStart",position);
    try {
      QDir dir(QString::fromStdString(Utf8(Directory())));
      const auto files=dir.entryList({"*.replay"},QDir::Files|QDir::NoSymLinks,QDir::Time);
      const int total=int(files.size());
      const int end=std::min(total,start+pageSize-1);
      if(start>1 && start>total){LocalPage(1);return;}
      prev->setEnabled(start>1);
      next->setEnabled(end<total);
      status->setText(!total?tr3("暂无本地录像","No saved replays","保存済みのリプレイはありません","저장된 리플레이가 없습니다"):
        QStringLiteral("%1 – %2   /   %3").arg(start).arg(end).arg(total));
      for(int i=start-1;i<end;++i) {
        const auto path=dir.filePath(files[i]);
        auto* label=new QLabel(files[i]);
        label->setTextFormat(Qt::PlainText);
        label->setObjectName("localReplay");
        label->setWordWrap(true);
        label->setToolTip(files[i].toHtmlEscaped());
        label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        rows->addWidget(label,i-start+1,0,1,4);
        QFile meta(path+".json");
        if(QFileInfo(meta).isSymLink() || !meta.open(QIODevice::ReadOnly) || meta.size()>16384)continue;
        try {
          auto info=Json::parse(meta.readAll().toStdString());
          if(!info.contains("size") || !info.contains("sha256"))continue;
          label->setText(QStringLiteral("%1   %2\n%3").arg(QString::fromStdString(info.at("nickname").get<std::string>()),
              Text(info,"score"),Text(info,"board")+(info.contains("ship") && Text(info,"board").contains("/ All") && Text(info,"ship")!="—" ? "  ·  "+Text(info,"ship"):QString())));
          if(Playable(info.value("boardId",-1),info.value("format",""))) {
            auto* play=PlayButton();
            rows->addWidget(play,i-start+1,5);
            connect(play,&QPushButton::clicked,this,[this,name=files[i]]{Play(name);});
          }
          auto* check=Button(tr3("校验","Verify","検証","검증"));
          check->setObjectName("verifyReplay");
          rows->addWidget(check,i-start+1,4);
          connect(check,&QPushButton::clicked,this,[this,check,path,info]{
            QFile file(path);
            bool ok=false;
            if(!QFileInfo(file).isSymLink() && file.open(QIODevice::ReadOnly) &&
               file.size()>0 && file.size()<=community::kReplayEncodingLimit && info.at("size")==file.size()) {
              const auto bytes=file.read(community::kReplayEncodingLimit);
              ok=bytes.size()==file.size() && info.at("sha256")==community::ReplaySha256(
                  {reinterpret_cast<const uint8_t*>(bytes.constData()),size_t(bytes.size())});
            }
            check->setText(ok?tr3("完整","OK","正常","정상"):tr3("异常","Invalid","異常","이상"));
          });
        } catch(const Json::exception&) { /* Old and damaged metadata leave the filename visible. */ }
      }
    } catch(const std::exception& e){Failed(e);}
  }
  // Optional native columns may be absent on scores from independent ports.
  static int Column(const Json& row,int id) {
    const auto cols=row.find("columns");
    if(cols==row.end() || !cols->is_array())return -1;
    for(const auto& c:*cols) {
      if(!c.is_object() || !c.contains("id") || c["id"]!=id || !c.contains("value"))continue;
      const auto& v=c["value"];
      if(v.is_number_integer() && v>=0 && v<=65535)return v.get<int>();
      if(v.is_string()) {
        bool ok=false;
        const int n=QString::fromStdString(v.get<std::string>()).toInt(&ok);
        if(ok && n>=0 && n<=65535)return n;
      }
    }
    return -1;
  }
  static int Ps4Field(const Json& row,const char* key,const char* prefix,bool allowComment) {
    const auto field=row.find(key);
    if(field!=row.end() && field->is_number_integer() && *field>=0 && *field<2048)
      return field->get<int>();
    // Original M2 score comments carry the same selector even without a replay.
    if(!allowComment)return -1;
    const auto comment=row.find("comment_base64");
    if(comment==row.end() || !comment->is_string())return -1;
    const auto& encoded=comment->get_ref<const std::string&>();
    if(encoded.size()!=88)return -1;
    auto data=QByteArray::fromBase64(QByteArray::fromStdString(encoded),QByteArray::AbortOnBase64DecodingErrors);
    if(data.size()!=64)return -1;
    const auto end=data.indexOf('\0');
    if(end>=0)data.truncate(end);
    int result=-1;
    for(const auto& part:data.split(',')) {
      if(!part.startsWith(prefix))continue;
      if(result!=-1 || part.size()<4 || part.size()>7)return -1;
      result=0;
      for(auto digit:part.mid(3)) {
        if(digit<'0' || digit>'9')return -1;
        result=result*10+digit-'0';
      }
    }
    return result<2048?result:-1;
  }
  bool Aggregate(int id) const {
    return (game=="daioujou" && id==99) || (game=="esprade" && (id==88 || id==99));
  }
  QString Stage(const Json& row) const {
    const auto id=boards[selected].id;
    if(Aggregate(id))return "—";
    if(game=="futari" || game=="espgaluda2" || game=="guwange" || game=="sdoj") {
      const int n=Column(row,game=="futari"?6:game=="espgaluda2"?0x1000000c:0x10000006);
      const int count=(game=="espgaluda2" || game=="guwange")?6:5;
      if(n==count)return "ALL";
      return n>=0 && n<count?QString::number(n+1):QStringLiteral("—");
    }
    // M2 stores a scene, not a stage number. Interpret the native ranking
    // scene tables separately, including ending and second-loop flags.
    const int n=Ps4Field(row,"replay_stage","U1=",true);
    if(n<0)return "—";
    if(game=="ketsui") {
      const int scene=n%64;
      if(n>=192 || scene<4 || scene>31 || scene==28)return "—";
      const bool loops=id<30;
      const QString prefix=!loops?"":n<64?"1-":"2-";
      return prefix+(scene==31?QStringLiteral("ALL"):QString::number(std::min(5,1+(scene-4)/5)));
    }
    if(game=="daioujou") {
      const int scene=n%128;
      if(n>=256 || scene<3 || scene>39)return "—";
      const QString prefix=n<128?"1-":"2-";
      if(scene==35 || scene>=38)return prefix+"ALL";
      return prefix+QString::number(scene<9?1:scene<14?2:scene<19?3:scene<26?4:5);
    }
    if(game=="garegga") {
      if(n==14)return "ALL";
      if(n<14)return QString::number(1+n/2);
    }
    if(game=="esprade") {
      // The first three stages can appear in any order.
      if(n<18)return QString::number(1+(n%6)/2);
      if(n<20)return "4";
      if(n<25)return "5";
      if(n==25 || n==26)return "ALL";
    }
    if(game=="feveron") {
      if(id/10%2)return "TA";
      if(n==20 || n==21)return "ALL";
      if(n>=4 && n<=19)return QString::number(std::min(5,1+(n-4)/3));
    }
    return "—";
  }
  QString Ship(const Json& row) const {
    if(row.contains("ship") && row.at("ship").is_string() && !row.at("ship").empty())return Text(row,"ship");
    const auto& board=boards[selected];
    const auto& filters=board.filters;
    auto ship=filters[ShipLevel()];
    if(ship=="All" || ship=="unclassified")ship.clear();
    if(game=="futari") {
      const int character=Column(row,4),shot=Column(row,5);
      const int family=board.id/100;
      if(family==3)return "Reco / Palm";
      if(character==0 || character==1) {
        const QString pilot=character==0?"Reco":"Palm";
        if(family==5 || family==6)return pilot;
        if(shot==0 || shot==1)return pilot+(shot==0?" Normal":" Abnormal");
        if(!ship.startsWith(pilot))return pilot;
      }
    } else if(game=="espgaluda2" || game=="guwange") {
      const int character=Column(row,0x10000008);
      if(character>=0 && character<3) {
        static const char* guwange[]={"Shishin","Kosame","Gensuke"};
        static const char* galuda[]={"Ageha","Tateha","Asagi"};
        if(game=="guwange")return guwange[character];
        return character==2 && (filters[0]=="Black Label" || filters[0]=="BL Novice")?
            "Seseri":galuda[character];
      }
    } else if(game=="sdoj") {
      if(!filters[2].isEmpty())ship+=" · "+filters[2];
    } else {
      const int c=Ps4Field(row,"replay_character","U0=",ship.isEmpty() && !Aggregate(board.id));
      if(c>=0) {
        if(game=="ketsui" && c<8)return c<4?"Type A":"Type B";
        if(game=="daioujou" && c<6) {
          static const char* dolls[]={"Shotia","Leinyan","Exy"};
          return QStringLiteral("%1 · %2").arg(c%2?"B":"A",dolls[c/2]);
        }
        if(game=="esprade" && c<8) {
          static const char* pilots[]={"Yusuke","J-B","Irori","Alice"};
          return pilots[c%4];
        }
        if(game=="feveron" && (c&255)<=0x34 && (c&15)<=4) {
          static const char* pilots[]={"Type A","Type B","Type C","Uotaro/Poko"};
          return pilots[(c>>8)&3];
        }
        if(game=="garegga" && c<128) {
          static const char* pilots[]={"Silver Sword","Grass Hopper","Flying Baron","Wild Snail",
                                      "Gain","Chitta","Miyamoto","Bornnam"};
          return pilots[c>>4];
        }
      }
      if(game=="daioujou" && !filters[2].isEmpty())ship+=" · "+filters[2];
    }
    return ship.isEmpty()?QStringLiteral("—"):ship;
  }
  void ShowRows(const Json& page) {
    const auto& records=page.at(page.contains("rows")?"rows":"entries");
    const auto total=page.at("total").get<int>();
    if(start>1 && records.empty()){Load(1);return;}
    const int end=start+int(records.size())-1;
    status->setText(records.empty()?tr3("暂无成绩","No scores yet","記録がありません","아직 기록이 없습니다"):
      QStringLiteral("%1 – %2   /   %3").arg(start).arg(end).arg(total));
    prev->setEnabled(start>1);
    next->setEnabled(end<total && !records.empty());
    if(records.empty())return;
    auto cell=[&](int y,int x,QString text) {
      auto* label=new QLabel(text);
      label->setTextFormat(Qt::PlainText);
      label->setObjectName(y?"scoreCell":"label");
      if(x==1 || x==2){
        label->setWordWrap(true);
        label->setMinimumWidth(x==1?58:76);
        label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
      }
      label->setAlignment((x==4?Qt::AlignRight:x==3?Qt::AlignHCenter:Qt::AlignLeft)|Qt::AlignVCenter);
      rows->addWidget(label,y,x);
      return label;
    };
    cell(0,0,"#");
    cell(0,1,tr3("玩家","Player","プレイヤー","플레이어"));
    cell(0,2,tr3("机体","Ship","機体","기체"));
    cell(0,3,"Stage");
    cell(0,4,tr3("得分","Score","スコア","점수"));
    cell(0,5,"Replay");
    int y=0;
    for(const auto& row:records) {
      cell(++y,0,QString::number(row.at("rank").get<int>()));
      auto* player=cell(y,1,QString::fromStdString(row.at("nickname").get<std::string>()));
      player->setToolTip(Text(row,"build").toHtmlEscaped());
      auto score=QString::fromStdString(Score(row));
      for(int i=int(score.size())-3;i>0;i-=3)score.insert(i,',');
      auto* pilot=cell(y,2,Ship(row));
      pilot->setObjectName("scoreShip");
      cell(y,3,Stage(row))->setObjectName("scoreStage");
      cell(y,4,score);
      if((row.contains("replay") && row.at("replay").is_object()) ||
         (row.contains("replay_id") && row.at("replay_id").is_string())) {
        auto* save=Button(tr3("下载","Download","ダウンロード","다운로드"));
        save->setObjectName("downloadReplay");
        rows->addWidget(save,y,5);
        connect(save,&QPushButton::clicked,this,[this,row,save]{Download(row,save);});
        const auto format=row.contains("entry_id")?row.at("replay").value("format",""):row.value("replay_format","");
        if(Playable(boards[selected].id,format)) {
          auto* play=PlayButton();
          rows->addWidget(play,y,6);
          connect(play,&QPushButton::clicked,this,[this,row,save]{Download(row,save,true);});
        }
      } else cell(y,5,QStringLiteral("—"));
    }
  }
  void Load(int position) {
    if(local->isChecked()){LocalPage(position);return;}
    if(selected<0)return;
    Clear();
    start=onlineStart=position;
    Remember("onlineStart",position);
    const int id=boards[selected].id;
    const auto rules=boards[selected].filters[3].toStdString();
    Run([=](const evac::Client& api){return api.Leaderboard(id,rules,position,pageSize);},
        [this](const Json& page){ShowRows(page);},true);
  }
 public:
  Rankings(const fs::path& dir,std::string id,Language language,QSettings* memory,QScrollArea* scroll,
           const Provider* registration,const Provider* active)
      :root(dir),game(std::move(id)),profile(registration),playbackSelected(registration==active),lang(language),state(memory) {
    setObjectName("panel");
    panel->setSizeConstraint(QLayout::SetMinimumSize);
    panel->setContentsMargins(16,14,16,14);
    panel->setSpacing(12);
    auto* toolbar=new QHBoxLayout;
    const char* ids[]={"boardModes",ShipLevel()==2?"boardDifficulty":"boardShips",
                       ShipLevel()==2?"boardShips":"boardVariants","boardRules"};
    for(int i=0;i<4;++i) {
      auto* bar=tabs[i]=new QTabBar;
      bar->setObjectName(ids[i]);
      bar->setDrawBase(false);
      bar->setExpanding(false);
      bar->setUsesScrollButtons(true);
      bar->setElideMode(Qt::ElideNone);
      bar->setCursor(Qt::PointingHandCursor);
      bar->installEventFilter(scroll);
      bar->hide();
      panel->addWidget(bar);
      connect(bar,&QTabBar::currentChanged,this,[this,i](int n){if(n>=0)Select(i,1);});
    }
    toolbar->setSpacing(8);
    retry=Button(tr3("刷新","Refresh","更新","새로 고침"));
    toolbar->addWidget(retry);
    local=Button(tr3("本地录像","Saved replays","保存済み","저장된 리플레이"));
    local->setObjectName("localReplays");
    local->setCheckable(true);
    toolbar->addWidget(local);
    connect(local,&QPushButton::toggled,this,[this](bool offline){
      Remember("local",offline);
      for(auto* bar:tabs)bar->hide();
      local->setText(offline?tr3("返回榜单","Online scores","ランキングへ","온라인 점수"):tr3("本地录像","Saved replays","保存済み","저장된 리플레이"));
      Refresh();
    });
    panel->addLayout(toolbar);
    status->setObjectName("sub");
    status->setWordWrap(true);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    status->setTextFormat(Qt::PlainText);
    toolbar->insertWidget(0,status,1);
    status->setMinimumWidth(70);
    panel->addLayout(rows);
    rows->setHorizontalSpacing(12);
    rows->setVerticalSpacing(8);
    rows->setColumnStretch(1,5);
    rows->setColumnStretch(2,4);
    auto* footer=new QHBoxLayout;
    folder=Button(tr3("打开录像目录","Replay folder","保存先を開く","리플레이 폴더"));
    prev=Button(tr3("上一页","Previous","前へ","이전"));
    next=Button(tr3("下一页","Next","次へ","다음"));
    footer->addWidget(folder);footer->addStretch();footer->addWidget(prev);footer->addWidget(next);
    panel->addLayout(footer);
    connect(folder,&QPushButton::clicked,this,[this]{
      try {
        auto dir=Directory();
        fs::create_directories(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(Utf8(dir))));
      }catch(const std::exception& e){Failed(e);}
    });
    if(state) {
      onlineStart=std::clamp(state->value("onlineStart",1).toInt(),1,1000000);
      localStart=std::clamp(state->value("localStart",1).toInt(),1,1000000);
      QSignalBlocker block(local);
      local->setChecked(state->value("local",false).toBool());
      if(local->isChecked())local->setText(tr3("返回榜单","Online scores","ランキングへ","온라인 점수"));
    }
    connect(retry,&QPushButton::clicked,this,[this]{Refresh();});
    connect(prev,&QPushButton::clicked,this,[this]{Load(std::max(1,start-pageSize));});
    connect(next,&QPushButton::clicked,this,[this]{Load(start+pageSize);});
    Clear();
  }
  void Refresh() {
    if(timer.isActive())return;
    if(local->isChecked()){LocalPage(localStart);return;}
    Clear();
    const auto key=selected>=0?boards[selected].key():state?state->value("board").toString():QString();
    Run([](const evac::Client& api){return api.Boards();},[this,key](const Json& items){
      QList<Board> fresh;
      for(const auto& item:items) {
        if(game=="ketsui" && item.value("id",-1)==99 && item.value("mode","")=="unclassified")continue;
        Board board{item.at(item.contains("view")?"view":"id").get<int>(),BoardFilters(game,item)};
        board.filters[3]=QString::fromStdString(item.value("rules","standard"));
        fresh<<board;
      }
      boards=std::move(fresh);
      selected=-1;
      for(auto* bar:tabs)bar->hide();
      if(boards.isEmpty()){status->setText(tr3("暂无榜单","No boards yet","ランキングがありません","아직 랭킹이 없습니다"));return;}
      selected=0;
      for(int i=0;i<boards.size();++i)if(boards[i].key()==key){selected=i;break;}
      Select(-1,boards[selected].key()==key?onlineStart:1);
    });
  }
};
}

void AddRankings(QVBoxLayout* layout,QWidget* guide,const fs::path& root,std::string_view game,
                 Language language,QSettings* state,QScrollArea* scroll,QVBoxLayout* sidebar,const Provider* active) {
  auto* header=new QHBoxLayout;
  const auto tips=QString::fromWCharArray(Translate(language,L"系统说明"));
  const auto title=QString::fromWCharArray(Translate(language,L"社区排行榜"));
  auto* text=new QLabel(tips);
  text->setObjectName("section");
  header->addWidget(text);
  header->addStretch();
  layout->addLayout(header);
  const Provider* profile=nullptr;
  if(active && active->community)profile=active;
  if(!profile && nativeRegistry.Find(game)) {
    for(const auto& p:nativeRegistry.providers)if(p.edition==game && p.community && p.builds.contains(kProviderTarget)) {
      profile=&p;break;
    }
  }
  if(profile)game=profile->leaderboard;
  if(root.empty() || (!evac::Client::Supported(game) && (!profile || profile->protocol.empty())))return;
  auto* rankings=new Rankings(root,std::string(game),language,state,scroll,profile,active);
  if(sidebar) {
    auto* heading=new QLabel(title);
    heading->setObjectName("section");
    sidebar->addWidget(heading);
    sidebar->addWidget(rankings);
    sidebar->addStretch();
    rankings->Refresh();
    return;
  }
  text->hide();
  auto* toggle=new QTabBar;
  toggle->setObjectName("openRankings");
  toggle->setDrawBase(false);
  toggle->setExpanding(false);
  toggle->setCursor(Qt::PointingHandCursor);
  toggle->installEventFilter(scroll);
  toggle->addTab(tips);
  toggle->addTab(title);
  header->insertWidget(0,toggle);
  rankings->hide();
  layout->addWidget(rankings);
  QObject::connect(toggle,&QTabBar::currentChanged,rankings,[=](int tab){
    const bool show=tab==1;
    guide->setVisible(!show);
    rankings->setVisible(show);
    if(state)state->setValue("rankings",show);
    if(show)rankings->Refresh();
  });
  if(state && state->value("rankings",false).toBool())toggle->setCurrentIndex(1);
}
}
