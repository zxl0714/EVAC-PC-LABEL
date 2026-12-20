#pragma once
#include <string_view>
#include <QPainter>
#include <QPainterPath>

namespace cave::launcher {
// Geometry follows the original evac-logo.png artwork. Keep the three lines
// separate so the small lettering lands on whole device pixels at any DPI.
inline void DrawBrand(QPainter& painter,QRectF target,bool dark,QRgb foreground) {
  const auto ink=[&](QRgb color){return QColor::fromRgb(dark?foreground:color);};
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  const double dpi=painter.device()->devicePixelRatioF();
  const double w=qRound(target.width()*dpi)/dpi;
  const auto y=[&](double ratio){return qRound((target.top()+ratio*target.height())*dpi)/dpi;};
  painter.translate(qRound(target.left()*dpi)/dpi,y(0));
  painter.scale(w/1750.,(y(.56)-y(0))/384.);
  static const QPainterPath word=[] {
    QPainterPath p;
    p.setFillRule(Qt::WindingFill);
    p.addRect(0,4,80,378);
    p.addRect(0,4,360,73);
    p.addRect(0,157,310,74);
    p.addRect(0,310,363,72);
    p.addPolygon(QPolygonF{{394,4},{482,4},{644,293},{810,4},{899,4},{684,384},{602,384}});
    p.addPolygon(QPolygonF{{805,384},{1013,0},{1100,0},{1304,384},{1215,384},{1057,77},{894,384}});
    p.moveTo(1750,4);p.lineTo(1420,4);p.cubicTo(1369,4,1330,43,1330,95);
    p.lineTo(1330,292);p.cubicTo(1330,345,1369,384,1420,384);
    p.lineTo(1750,384);p.lineTo(1750,310);p.lineTo(1434,310);
    p.quadTo(1410,310,1410,286);p.lineTo(1410,101);p.quadTo(1410,77,1434,77);
    p.lineTo(1750,77);p.closeSubpath();
    return p;
  }();
  painter.fillPath(word,ink(0x1d2b3b));
  painter.translate(1056,256);
  QPainterPath star;
  star.addEllipse(QPointF(),30,30);
  star.moveTo(-9,-60);star.quadTo(19,-86,48,-187);
  star.quadTo(29,-82,38,-46);star.quadTo(14,-63,-9,-60);
  for(int i=0;i<4;++i) {
    painter.fillPath(star,ink(0xb00088));
    painter.rotate(90);
  }
  painter.restore();

  // PC LABEL
  painter.save();
  painter.translate(qRound(target.left()*dpi)/dpi,y(.62));
  painter.scale(w/1750.,(y(.87)-y(.62))/173.);
  static const QPainterPath subtitle=[] {
    QPainterPath p;
    p.setFillRule(Qt::WindingFill);
    auto bar=[&](int x,int y,int width,int height){p.addRect(x,y,width,height);};
    auto stem=[&](int x){bar(x,0,44,173);};
    auto bowl=[&](int x,int top,int width,int bottom) {
      QPainterPath b;
      b.addRoundedRect(x,top,width,bottom-top,42,42);
      QPainterPath hole;
      hole.addRoundedRect(x+42,top+36,width-86,bottom-top-72,6,6);
      p.addPath(b);
      p.addPath(hole.toReversed());
    };
    stem(0);bowl(0,0,213,115);
    p.moveTo(450,0);p.lineTo(287,0);p.quadTo(237,0,237,46);p.lineTo(237,127);
    p.quadTo(237,173,287,173);p.lineTo(450,173);p.lineTo(450,137);
    p.lineTo(290,137);p.quadTo(282,137,282,129);p.lineTo(282,44);
    p.quadTo(282,36,290,36);p.lineTo(450,36);p.closeSubpath();
    stem(566);bar(566,137,212,36);
    p.moveTo(798,173);p.lineTo(798,48);p.quadTo(798,0,848,0);
    p.lineTo(960,0);p.quadTo(1011,0,1011,48);p.lineTo(1011,173);
    p.lineTo(965,173);p.lineTo(965,44);p.quadTo(965,36,957,36);
    p.lineTo(851,36);p.quadTo(843,36,843,44);p.lineTo(843,173);p.closeSubpath();
    bar(840,78,130,37);
    stem(1044);bowl(1044,0,204,105);bowl(1044,69,214,173);
    stem(1289);bar(1289,0,197,36);bar(1289,69,171,36);bar(1289,137,197,36);
    stem(1518);bar(1518,137,232,36);
    return p;
  }();
  painter.fillPath(subtitle,ink(0x49069b));
  painter.restore();

  // THE CAVE RECOMPILE PROJECT
  painter.save();
  painter.translate(qRound(target.left()*dpi)/dpi,y(.915));
  painter.scale(w/1750.,(y(1)-y(.915))/60.);
  painter.setPen(QPen(ink(0x424457),12,Qt::SolidLine,Qt::SquareCap,Qt::RoundJoin));
  painter.setBrush(Qt::NoBrush);
  static const QPainterPath caption=[] {
    QPainterPath line;
    int x=0;
    for(char c:std::string_view("THE CAVE RECOMPILE PROJECT")) {
      if(c==' '){x+=30;continue;}
      QPainterPath p;
      auto segment=[&](int a,int b,int u,int v){p.moveTo(a,b);p.lineTo(u,v);};
      switch(c) {
        case 'T':segment(6,6,56,6);segment(31,6,31,54);break;
        case 'H':segment(6,6,6,54);segment(56,6,56,54);segment(6,30,56,30);break;
        case 'E':segment(56,6,6,6);p.lineTo(6,54);p.lineTo(56,54);segment(6,30,47,30);break;
        case 'C':segment(56,6,15,6);p.quadTo(6,6,6,15);p.lineTo(6,45);p.quadTo(6,54,15,54);p.lineTo(56,54);break;
        case 'A':segment(6,54,6,15);p.quadTo(6,6,15,6);p.lineTo(47,6);p.quadTo(56,6,56,15);p.lineTo(56,54);segment(6,33,56,33);break;
        case 'V':segment(6,6,31,54);p.lineTo(56,6);break;
        case 'P':case 'R':segment(6,54,6,6);p.lineTo(47,6);p.quadTo(56,6,56,15);p.lineTo(56,24);p.quadTo(56,33,47,33);p.lineTo(6,33);
          if(c=='R')segment(34,33,56,54);
          break;
        case 'O':p.addRoundedRect(6,6,50,48,9,9);break;
        case 'M':segment(6,54,6,6);p.lineTo(36,35);p.lineTo(66,6);p.lineTo(66,54);break;
        case 'I':segment(6,6,6,54);break;
        case 'L':segment(6,6,6,54);p.lineTo(56,54);break;
        case 'J':segment(56,6,56,45);p.quadTo(56,54,47,54);p.lineTo(15,54);p.quadTo(6,54,6,45);break;
      }
      line.addPath(p.translated(x,0));
      x+=c=='I'?25:c=='M'?85:75;
    }
    return line;
  }();
  painter.scale(1750./(caption.boundingRect().width()+12),1);
  painter.drawPath(caption);
  painter.restore();
}
}
