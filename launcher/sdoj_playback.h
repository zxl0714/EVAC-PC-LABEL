#pragma once
#include "common/launch.h"
#include "common/settings.h"

class QImage;
namespace cave::launcher {
struct SdojNavigation {
  enum Phase { Intro, Created, Menu, Mode, Select, List, Confirm, Loaded, Done };
  Phase phase=Intro;
  int moves=0;
  bool xbox=false;
  // Returns a logical controller button, or -1 while waiting for the next screen.
  int Next(const QImage& frame);
};
inline bool SdojPlaybackBoard(int id) {
  return (id>=2 && id<=4) || id==7 || (id>=9 && id<=25) || (id>=85 && id<=90);
}
bool StageSdojReplay(const GamePaths&,const std::string& filename);
bool NavigateSdojReplay(const ChildProcess&,const Settings&,bool xbox);
}
