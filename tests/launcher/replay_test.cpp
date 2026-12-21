#include "launcher/sdoj_playback.h"
#include <QImage>
#include <QPainter>
#include <stdexcept>
using namespace cave::launcher;

void Check(bool value) {
  if(!value)throw std::runtime_error("Unexpected replay navigation");
}
int main() {
  Check(!SdojPlaybackBoard(35) && SdojPlaybackBoard(14) && SdojPlaybackBoard(23));
  for(bool xbox:{true,false}) {
    SdojNavigation nav;
    nav.xbox=xbox;
    QImage f(480,270,QImage::Format_RGB32);
    QPainter p(&f);
    auto clear=[&](QColor c){p.fillRect(f.rect(),c);};
    auto key=[&](int expected){Check(nav.Next(f)==expected);};
    clear(Qt::white);key(8);
    clear(Qt::black);key(-1);
    p.fillRect(182,150,8,7,Qt::green);key(4);key(-1);
    p.fillRect(223,150,8,7,Qt::green);key(4);key(-1);
    auto menu=[&](int y,bool arcade) {
      clear(Qt::cyan);
      QColor cursor(215,145,10);
      if(!arcade)p.fillRect(180,20,110,18,cursor);
      p.fillRect(50,y,6,6,cursor);
    };
    menu(81,false);key(xbox?-1:3);
    menu(81,!xbox);key(-1);key(0);
    const int replay=xbox?156:171;
    menu(replay+30,!xbox);key(0);
    menu(replay+15,!xbox);key(0);
    menu(replay,!xbox);key(4);key(-1);
    clear(QColor(110,55,25));key(-1);
    p.fillRect(130,50,35,6,Qt::white);key(4);key(-1);
    p.fillRect(165,107,150,56,Qt::black);
    p.fillRect(175,145,8,7,Qt::green);key(4);key(-1);
    p.fillRect(165,107,150,56,Qt::black);key(-1);
    p.fillRect(224,145,8,7,Qt::green);key(4);key(-1);
    Check(nav.phase==SdojNavigation::Done);
  }
}
