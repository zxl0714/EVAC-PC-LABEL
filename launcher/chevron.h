#pragma once
#include <QComboBox>
#include <QPainter>
#include <QEvent>

namespace cave::launcher {
struct Chevron final:QWidget {
  explicit Chevron(QComboBox* box):QWidget(box) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    box->installEventFilter(this);
    resize(16,16);
    move(box->width()-23,(box->height()-16)/2);
  }
  bool eventFilter(QObject* obj,QEvent* event) override {
    if(event->type()==QEvent::Wheel) {
      event->ignore();
      return true;
    }
    if(event->type()==QEvent::Resize) {
      auto* w=static_cast<QWidget*>(obj);
      move(w->width()-23,(w->height()-16)/2);
    }
    return false;
  }
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(parentWidget()->palette().color(QPalette::Text),1.6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    p.drawPolyline(QPolygonF{{4,6},{8,10},{12,6}});
  }
};
}
