#include "launcher/sdoj_playback.h"
#include "common/community/sdk/client.h"
#include "games/sdoj/community/replay_format.h"
#include <Windows.h>
#include <QFile>
#include <QImage>
#include <algorithm>

namespace cave::launcher {
namespace {
void RequireReplay(bool ok) {
  if(!ok)throw std::runtime_error("Invalid or incompatible SDOJ replay");
}
QByteArray Read(const fs::path& root,const std::string& name,int limit) {
  const auto path=DataChild(root,name);
  RequireReplay(path==root/FromUtf8(name) && !IsLinkedPath(path));
  QFile file(QString::fromStdWString(path.native()));
  RequireReplay(file.open(QIODevice::ReadOnly) && file.size()>0 && file.size()<=limit);
  auto data=file.read(limit);
  RequireReplay(data.size()==file.size());
  return data;
}
void Write(const fs::path& path,const QByteArray& bytes) {
  fs::create_directories(path.parent_path());
  QFile file(QString::fromStdWString(path.native()));
  RequireReplay(file.open(QIODevice::NewOnly|QIODevice::WriteOnly) &&
                file.write(bytes)==bytes.size() && file.flush());
}
}

// Only called with a new temporary profile. Never enumerate or replace player slots.
bool StageSdojReplay(const GamePaths& paths,const std::string& filename) {
  ValidateOutputs(paths);
  RequireReplay(paths.profile.parent_path()==paths.root/"user-data"/"sdoj" &&
                fs::is_empty(paths.profile) && filename.ends_with(".replay") &&
                filename.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_.")==filename.npos);
  const auto name="user-data/replays/sdoj/"+filename;
  const auto info=evac::Json::parse(Read(paths.root,name+".json",16384).toStdString());
  const int board=info.at("boardId").get<int>();
  RequireReplay(SdojPlaybackBoard(board) && info.at("game")=="sdoj" &&
                info.at("format")==sdoj::kReplayFormat &&
                filename==std::string(sdoj::kReplayFormat)+"-"+info.at("id").get<std::string>()+".replay");
  const auto data=Read(paths.root,name,sdoj::kReplayMaxBytes);
  const std::span bytes(reinterpret_cast<const uint8_t*>(data.constData()),size_t(data.size()));
  RequireReplay(info.at("size")==data.size() && info.at("sha256")==community::ReplaySha256(bytes));
  const auto record=sdoj::InspectReplay(bytes);
  RequireReplay(info.at("score")==std::to_string(record.score) &&
                sdoj::ViewCharacterType(board)==record.character_type);
  const bool xbox=board>=23 && board<=25;
  const std::string slot=xbox?"REPLAY_AR01.DAT":"REPLAY_XB01.DAT";
  const auto base=paths.profile/"B13EBABEBABEBABE"/"435A07E7";
  // Xbox content header: device, content type, UTF-16BE name, ASCII name, title ID.
  QByteArray header(328,0);
  header[3]=header[7]=1;
  for(int i=0;i<int(slot.size());++i)header[9+i*2]=header[264+i]=slot[i];
  header.replace(320,5,QByteArray::fromHex("435a07e701"));
  Write(base/"00000001"/slot/slot,data);
  Write(base/"Headers"/"00000001"/(slot+".header"),header);
  return xbox;
}

namespace {
// Read just the target client, never the desktop. Coordinates refer to a 480x270 viewport.
QImage Frame(HWND window) {
  RECT r{};
  if(!GetClientRect(window,&r) || r.right<320 || r.bottom<180 || r.right>7680 || r.bottom>4320)return {};
  BITMAPINFO bi{};
  bi.bmiHeader={sizeof(BITMAPINFOHEADER),r.right,-r.bottom,1,32,BI_RGB};
  void* bits=nullptr;
  auto dc=CreateCompatibleDC(nullptr);
  auto bitmap=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
  QImage image;
  if(dc && bitmap) {
    auto old=SelectObject(dc,bitmap);
    if(PrintWindow(window,dc,PW_CLIENTONLY|PW_RENDERFULLCONTENT)) {
      GdiFlush();
      const int w=std::min(r.right,r.bottom*16/9),h=std::min(r.bottom,r.right*9/16);
      QImage client(static_cast<uchar*>(bits),r.right,r.bottom,QImage::Format_RGB32);
      image=client.copy((r.right-w)/2,(r.bottom-h)/2,w,h).scaled(480,270,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    }
    SelectObject(dc,old);
  }
  if(bitmap)DeleteObject(bitmap);
  if(dc)DeleteDC(dc);
  return image;
}
bool Active(HWND w,DWORD pid) {
  DWORD owner{};
  return w && GetForegroundWindow()==w && GetWindowThreadProcessId(w,&owner) && owner==pid && !IsIconic(w);
}
bool Tap(HWND w,DWORD pid,int key) {
  if(!Active(w,pid))return false;
  const LPARAM scan=1|(MapVirtualKeyW(key,MAPVK_VK_TO_VSC)<<16)|((key>=VK_LEFT && key<=VK_DOWN)?1<<24:0);
  if(!PostMessageW(w,WM_KEYDOWN,key,scan))return false;
  Sleep(100);
  DWORD owner{};
  return GetWindowThreadProcessId(w,&owner) && owner==pid &&
         PostMessageW(w,WM_KEYUP,key,scan|0xc0000000) && Active(w,pid);
}
}

int SdojNavigation::Next(const QImage& frame) {
  auto count=[&](int left,int top,int width,int height,auto test) {
    int n=0;
    for(int y=top;y<top+height;++y)for(int x=left;x<left+width;++x) {
      auto c=frame.pixel(x,y);
      if(test(qRed(c),qGreen(c),qBlue(c)))++n;
    }
    return n;
  };
  auto green=[](int r,int g,int b){return g>100 && g>r+20 && g>b+35;};
  auto gold=[](int r,int g,int b){return r>130 && r>g && g>b+40;};
  auto cyan=[](int r,int g,int b){return g>120 && b>135 && r+45<g;};
  auto dark=[](int r,int g,int b){return r<45 && g<45 && b<65;};
  auto brown=[](int r,int g,int b){return r>60 && r>g+23 && g>b+4;};
  const bool dialog=count(170,114,140,23,dark)>2000;
  const bool menu=count(66,92,142,97,cyan)>900;
  const bool list=count(117,65,245,148,brown)>15000;
  int button=-1;
  switch(phase) {
    case Intro:
      if(dialog && count(177,145,17,16,green)>9){button=4;phase=Created;}
      else if(!dialog)button=8;
      break;
    case Created:
      if(dialog && count(219,143,17,18,green)>9){button=4;phase=Menu;}
      break;
    case Menu:
      if(menu && count(45,74,17,16,gold)>6 && count(177,18,126,24,gold)>250) {
        if(!xbox)button=3;
        phase=Mode;
      }
      break;
    case Mode:
      if(menu && (xbox || count(177,18,126,24,gold)<50))phase=Select;
      break;
    case Select:
      if(!menu)break;
      if(count(45,xbox?149:164,17,16,gold)>6){button=4;phase=List;}
      else if(moves<5 && (count(45,74,17,16,gold)>6 || count(45,xbox?179:194,17,16,gold)>6 ||
                          count(45,xbox?164:179,17,16,gold)>6)){button=0;++moves;}
      break;
    case List:
      if(list && !dialog && count(120,47,230,14,[](int r,int g,int b){return r>170 && g>170 && b>170;})>60)
        {button=4;phase=Confirm;}
      break;
    case Confirm:
      if(list && dialog && count(171,138,17,18,green)>9){button=4;phase=Loaded;}
      break;
    case Done:break;
    case Loaded:
      if(list && dialog && count(219,138,17,18,green)>9){phase=Done;return 4;}
      break;
  }
  return button;
}

bool NavigateSdojReplay(const ChildProcess& child,const Settings& config,bool xbox) {
  SdojNavigation nav;
  nav.xbox=xbox;
  for(int k:{0,3,4,8})if(config.keyboard[k].keys.empty())return false;
  const auto pid=child.pid();
  const auto until=GetTickCount64()+55000;
  HWND window=nullptr;
  while(GetTickCount64()<until && !child.ExitCode()) {
    Sleep(190);
    if(!window) {
      if(!Active(GetForegroundWindow(),pid))continue;
      window=GetForegroundWindow();
    }
    if(!Active(window,pid))return false;
    const auto frame=Frame(window);
    if(frame.isNull())continue;
    const int button=nav.Next(frame);
    if(button>=0) {
      if(!Tap(window,pid,config.keyboard[button].keys.front()))return false;
      if(nav.phase==SdojNavigation::Done)return true;
      Sleep(button==8?490:290);
    }
  }
  return false;
}
}
