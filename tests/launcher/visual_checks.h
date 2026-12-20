// Render the production layout at representative sizes/DPI without opening a
// visible window. Installation states below are authored visual examples.
void SaveVisual(const QImage& image,const fs::path& path) {
  Require(image.save(QString::fromStdWString(path.wstring()),"PNG"),"Save visual check output");
}
void DragVisualChecks(const fs::path& output) {
  Require(!fs::exists(output) && fs::create_directory(output),"Drag visual output must be fresh");
  Fixture fixture;Frame frame(fixture.root);auto& app=frame.app;
  app.layout={1080,900,0};
  for(auto& row:app.rows) {row.inspection.state="ready";row.inspection.data_state=DataState::Verified;}
  LibraryRenderer renderer{language};
  QImage bitmap(1080,900,QImage::Format_RGB32);
  const auto render=[&] {
    const auto drag=app.DragPreview();
    QPainter canvas(&bitmap);
    renderer.Draw(canvas,app.layout,app.rows,app.selected,app.hover,false,L"",{},true,0,{},&app.library,false,drag?&*drag:nullptr);
    canvas.end();
    return std::vector<BYTE>(bitmap.constBits(),bitmap.constBits()+bitmap.sizeInBytes());
  };
  const auto normal=render();
  const auto source=app.layout.card(0),destination=app.layout.card(1);
  const auto scale=float(GetDpiForWindow(app.hwnd))/96;
  const auto point=[&](float x,float y){return MAKELPARAM(int(x*scale),int(y*scale));};
  App::Window(app.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,point(source.left+30,source.top+30));
  App::Window(app.hwnd,WM_MOUSEMOVE,MK_LBUTTON,point(destination.left+45,destination.top+45));
  const auto held=render();
  App::Window(app.hwnd,WM_MOUSEMOVE,MK_LBUTTON,point(destination.left+63,destination.top+57));
  const auto moved=render();
  unsigned changed{},followed{},outside_changed{};
  for(unsigned y=0;y<900;++y)for(unsigned x=0;x<1080;++x) {
    const auto p=(y*1080+x)*4;
    const bool different=std::memcmp(normal.data()+p,moved.data()+p,4)!=0;
    if(y<unsigned(app.layout.header()-2) || y>=unsigned(app.layout.footer()))
      outside_changed+=different;
    changed+=different;followed+=std::memcmp(held.data()+p,moved.data()+p,4)!=0;
  }
  Require(!outside_changed,"Dragging painted over fixed header/footer controls");
  Require(changed>1000 && followed>1000,"Floating card pixels did not follow pointer movement");
  SaveVisual(bitmap,output/"covers-drag.png");
  App::Window(app.hwnd,WM_KEYDOWN,VK_ESCAPE,0);
  const auto cancelled=render();
  Require(normal==cancelled,"Cancelled drag left stale pixels");
}
void VisualChecks(const fs::path& output,bool initial_covers=false) {
  Require(!fs::exists(output) && fs::create_directory(output),"Visual output must be a fresh directory");
  const auto previous=language;
  std::vector<std::array<UINT,3>> sizes{{1080u,900u,96u},{720u,520u,144u}};
  if(initial_covers) {
    sizes.clear();
    for(const auto monitor:std::array{std::array{1920u,1040u,96u},std::array{1920u,1030u,120u},
                                     std::array{1920u,1020u,144u},std::array{2560u,1380u,144u}}) {
      const auto dpi=monitor[2];const auto scale=float(dpi)/96;
      const auto frame_width=int(34*scale),frame_height=int(40*scale);
      const auto window=cave::launcher::InitialCoverWindowSize(monitor[0],monitor[1],dpi,frame_width,frame_height,LauncherCatalogue().size());
      sizes.push_back({UINT((window.width-frame_width)/scale),UINT((window.height-frame_height)/scale),dpi});
    }
  }
  for(const auto current:{Language::Chinese,Language::English,Language::Japanese}) {
    language=current;
    for(const auto dimensions:sizes) {
      for(const auto selected:{std::size_t(4),LauncherCatalogue().size()-1}) {
        const auto dpi=dimensions[2];const auto scale=float(dpi)/96;
        const auto width=UINT(dimensions[0]*scale),height=UINT(dimensions[1]*scale);
        LibraryRenderer renderer{language};
        QImage bitmap(width,height,QImage::Format_RGB32);
        bitmap.setDevicePixelRatio(scale);
        Layout layout{float(dimensions[0]),float(dimensions[1]),0};
        layout.scroll=std::clamp(float(selected/layout.columns())*(layout.row_height()+layout.row_gap())+layout.row_height()-layout.viewport_height(),0.f,layout.max_scroll());
        std::vector<Row> rows(LauncherCatalogue().size());
        for(size_t index=0;index<rows.size();++index) {
          rows[index].inspection.state=LauncherCatalogue()[index].coming_soon?"coming_soon":"ready";
          rows[index].inspection.data_state=DataState::Verified;
        }
        rows[2].inspection.state="missing_data";
        rows[2].inspection.data_state=DataState::Missing;
        QPainter canvas(&bitmap);renderer.Draw(canvas,layout,rows,selected,-1,false,L"",{},true);
        canvas.end();
        if(!initial_covers && dpi==144 && selected==4) {
          // Measure the visible text and chevron independently on a white card.
          const auto badge=LayoutDetails(layout.card(selected));
          QRect arrow,caption;
          bool inArrow=false,gap=false;
          for(int x=qRound(badge.right*scale)-1;x>=qRound(badge.left*scale);--x) {
            QRect column;
            for(int y=qRound(badge.top*scale);y<qRound(badge.bottom*scale);++y)
              if(qRed(bitmap.pixel(x,y))<235)column|=QRect(x,y,1,1);
            if(column.isEmpty()) {if(inArrow)gap=true;continue;}
            if(gap)caption|=column;
            else {arrow|=column;inArrow=true;}
          }
          Require(!arrow.isEmpty() && !caption.isEmpty() &&
                  std::abs(arrow.top()+arrow.bottom()-caption.top()-caption.bottom())<=1,
                  "Details text and chevron must share the same visual center");
        }
        const auto prefix=std::string("covers-")+(selected==4?"":"last-");
        const auto path=output/(prefix+std::string(cave::launcher::LanguageCode(current))+"-"+std::to_string(dimensions[0])+"x"+std::to_string(dimensions[1])+"-"+std::to_string(dpi)+"dpi.png");
        SaveVisual(bitmap,path);
        const auto* pixels=bitmap.constBits();
        const auto first_ink=[&](ViewRect region) {
          for(auto y=UINT(region.top*scale);y<UINT(region.bottom*scale) && y<height;++y)
            for(auto x=UINT(region.left*scale);x<UINT(region.right*scale) && x<width;++x) {
              const auto p=&pixels[(std::size_t(y)*width+x)*4];
              if(std::abs(int(p[0])-240)+std::abs(int(p[1])-244)+std::abs(int(p[2])-243)>40)return float(y)/scale;
            }
          return -1.f;
        };
        const auto brand=first_ink(layout.brand());
        const auto first=layout.big_picture_button(),last=layout.settings_button();
        const auto choices=first_ink({first.left,first.top,last.right,last.bottom});
        Require(brand>=0 && choices>=0 && std::abs(brand-choices)<=11,"Visible logo and language glyphs are not top-aligned");
        Require(first_ink({layout.margin(),layout.brand().bottom+1,layout.width-layout.margin(),layout.header()-2})<0,
                "Header gap still contains a permanent helper label");
        std::cout<<"visual "<<path.filename().string()<<" logo_top="<<brand<<" language_top="<<choices<<"\n";
      }
    }
  }
  language=previous;
}
