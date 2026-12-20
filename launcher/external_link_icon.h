#pragma once
#include <QPainter>

namespace cave::launcher {
inline void DrawExternalLinkIcon(QPainter& painter,QPointF origin,QRgb ink) {
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.translate(origin);
  painter.setPen(QPen(QColor::fromRgb(ink),1.45,Qt::SolidLine,Qt::FlatCap));
  const QLineF lines[]={
    {0,3,6,3},{0,2.3,0,14},{0,14,11,14},{11,14,11,8},
    {5,9,14,0},{8,0,14.7,0},{14,0,14,6}
  };
  painter.drawLines(lines,7);
  painter.restore();
}
} // namespace cave::launcher
