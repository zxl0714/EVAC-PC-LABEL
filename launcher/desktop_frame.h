#pragma once
#include "launcher/library_view.h"
#include <Windows.h>
#include <windowsx.h>

namespace cave::launcher {
// All non-client measurements are physical pixels. Keep the library and its
// embedded Qt pages in their existing client coordinate system.
struct DesktopFrame {
  int hover=0,pressed=0;
  QSize regionSize;
  void ResizeRegion(HWND window) {
    // Classic themes can clip the top corners even when DWM rounding is off.
    RECT rect{};
    if(!GetWindowRect(window,&rect))return;
    const QSize size(rect.right-rect.left,rect.bottom-rect.top);
    if(size.isEmpty() || size==regionSize)return;
    auto region=CreateRectRgn(0,0,size.width(),size.height());
    if(!region)return;
    regionSize=size; // SetWindowRgn may synchronously send another WM_SIZE.
    if(!SetWindowRgn(window,region,TRUE)) {
      regionSize={};
      DeleteObject(region);
    }
  }
  static int Height(UINT dpi){return MulDiv(32,dpi,96);}
  static int ButtonWidth(UINT dpi){return MulDiv(46,dpi,96);}
  static bool Button(int hit){return hit==HTMINBUTTON || hit==HTMAXBUTTON || hit==HTCLOSE;}

  // Windows may extend a maximized thick frame beyond the monitor.
  static RECT Visible(HWND window,RECT bounds) {
    MONITORINFO monitor{sizeof(monitor)};
    RECT visible{};
    if(IsZoomed(window) && GetMonitorInfoW(MonitorFromRect(&bounds,MONITOR_DEFAULTTONEAREST),&monitor)
       && IntersectRect(&visible,&bounds,&monitor.rcWork))return visible;
    return bounds;
  }
  static int Hit(HWND window,POINT pt) {
    RECT r{};
    GetWindowRect(window,&r);
    r=Visible(window,r);
    if(!PtInRect(&r,pt))return HTNOWHERE;
    const int dpi=GetDpiForWindow(window);
    if(!IsZoomed(window)) {
      const int edge=MulDiv(6,dpi,96);
      const bool left=pt.x<r.left+edge,right=pt.x>=r.right-edge;
      if(pt.y<r.top+edge)return left?HTTOPLEFT:right?HTTOPRIGHT:HTTOP;
      if(pt.y>=r.bottom-edge)return left?HTBOTTOMLEFT:right?HTBOTTOMRIGHT:HTBOTTOM;
      if(left || right)return left?HTLEFT:HTRIGHT;
    }
    if(pt.y>=r.top+Height(dpi))return HTCLIENT;
    const int slot=(r.right-1-pt.x)/ButtonWidth(dpi);
    return slot==0?HTCLOSE:slot==1?HTMAXBUTTON:slot==2?HTMINBUTTON:HTCAPTION;
  }

  void Paint(HWND window,const DesktopPalette& colors,Language language) const {
    RECT r{};
    if(IsIconic(window) || !GetWindowRect(window,&r))return;
    const RECT outer=r;
    r=Visible(window,r);
    const int width=r.right-r.left,height=r.bottom-r.top;
    const int dpi=GetDpiForWindow(window),bar=Height(dpi),button=ButtonWidth(dpi);
    if(width<3*button || height<=bar || bar<=0)return;
    const auto bg=QColor::fromRgb(colors.background);
    const auto border=QColor::fromRgb(colors.border);
    QImage pixels(width,bar,QImage::Format_RGB32);
    pixels.fill(bg);
    QPainter p(&pixels);
    const bool zoom=IsZoomed(window);
    // Paint the outline underneath the caption buttons, so their hover
    // backgrounds reach the outermost pixel on both the top and right.
    if(!zoom) {
      p.fillRect(0,0,width,1,border);
      p.fillRect(0,0,1,bar,border);
      p.fillRect(width-1,0,1,bar,border);
    }
    const auto ink=QColor::fromRgb(GetActiveWindow()==window?colors.text:colors.secondary);
    p.setPen(ink);
    auto font=LauncherFont(language);
    font.setPixelSize(MulDiv(13,dpi,96));
    font.setWeight(QFont::DemiBold);
    p.setFont(font);
    const int inset=MulDiv(16,dpi,96);
    p.drawText(QRect(inset,0,width-inset-3*button,bar),Qt::AlignLeft|Qt::AlignVCenter,
               QString::fromStdWString(LauncherCaption()));
    const int size=MulDiv(10,dpi,96);
    const int stroke=std::max(1,MulDiv(1,dpi,96));
    int x=width;
    for(int hit:{HTCLOSE,HTMAXBUTTON,HTMINBUTTON}) {
      x-=button;
      const bool active=hover==hit && (!pressed || pressed==hit);
      QColor fill=bg;
      if(active) {
        fill=hit==HTCLOSE?QColor(210,48,55):QColor::fromRgb(pressed?colors.border:colors.hover);
        p.fillRect(x,0,button,bar,fill);
      }
      p.setPen(QPen(active && hit==HTCLOSE?QColor(Qt::white):ink,stroke));
      const int left=x+(button-size)/2,top=(bar-size)/2;
      if(hit==HTMINBUTTON)p.drawLine(left,bar/2,left+size,bar/2);
      else if(hit==HTCLOSE) {
        p.setRenderHint(QPainter::Antialiasing,true);
        p.drawLine(left,top,left+size,top+size);
        p.drawLine(left,top+size,left+size,top);
        p.setRenderHint(QPainter::Antialiasing,false);
      } else if(zoom) {
        const int d=MulDiv(2,dpi,96);
        p.drawRect(left+d,top,size-d,size-d);
        p.setBrush(fill);
        p.drawRect(left,top+d,size-d,size-d);
        p.setBrush(Qt::NoBrush);
      } else p.drawRect(left,top,size,size);
    }
    p.end();
    auto dc=GetWindowDC(window);
    if(!dc)return;
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=width;
    info.bmiHeader.biHeight=-bar;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    info.bmiHeader.biCompression=BI_RGB;
    SetDIBitsToDevice(dc,r.left-outer.left,r.top-outer.top,width,bar,0,0,0,bar,pixels.constBits(),&info,DIB_RGB_COLORS);
    if(!zoom) {
      SetDCBrushColor(dc,RGB(border.red(),border.green(),border.blue()));
      const auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
      const RECT left{0,bar,1,height},right{width-1,bar,width,height},bottom{0,height-1,width,height};
      FillRect(dc,&left,brush);
      FillRect(dc,&right,brush);
      FillRect(dc,&bottom,brush);
    }
    ReleaseDC(window,dc);
  }
};
}
