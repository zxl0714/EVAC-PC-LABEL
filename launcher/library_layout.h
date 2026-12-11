#pragma once
#include "launcher/game_library.h"
#include "launcher/window_size.h"
#include "launcher/view_rect.h"
#include <numeric>
#include <optional>
#include "launcher/sdoj_project.h"

namespace cave::launcher {
inline constexpr int kThemeFocus=17;
inline constexpr int kSpelunkompFocus=18;
struct Layout {
  float width{},height{},scroll{};
  size_t game_count=LauncherCatalogue().size();
  bool narrow() const {return width<800;}
  float margin() const {return cave::launcher::CoverMargin(width);}
  float header() const {return cave::launcher::kCoverHeaderHeight;}
  float footer() const {return height-cave::launcher::kFooterHeight;}
  float row_height() const {return cave::launcher::CoverHeight(cover_width());}
  float viewport_height() const {return std::max(0.f,footer()-header());}
  size_t columns() const {return cave::launcher::CoverColumns(width);}
  float cover_width() const {return cave::launcher::CoverWidth(width);}
  float row_gap() const {return cave::launcher::kCoverRowGap;}
  float content_height() const {
    return game_count?float((game_count+columns()-1)/columns())*(row_height()+row_gap())-row_gap():0.f;
  }
  float max_scroll() const {return std::max(0.f,content_height()-viewport_height());}
  ViewRect card(size_t index) const {
    const auto top=header()+float(index/columns())*(row_height()+row_gap())-scroll;
    const auto left=margin()+float(index%columns())*(cover_width()+cave::launcher::kCoverColumnGap);
    return {left,top,left+cover_width(),top+row_height()};
  }
  std::optional<size_t> drop_position(float x,float y) const {
    if(!game_count || x<margin() || x>=width-margin() || y<header() || y>=footer())return {};
    const auto row=size_t(std::max(0.f,y-header()+scroll+row_gap()/2)/(row_height()+row_gap()));
    const auto column=std::min(columns()-1,size_t((x-margin()+kCoverColumnGap/2)/(cover_width()+kCoverColumnGap)));
    return std::min(row*columns()+column,game_count-1);
  }
  ViewRect play() const {
    const auto right=width-margin();
    return {right-(narrow()?150.f:176.f),height-64,right,height-14};
  }
  ViewRect utility_button(size_t index) const {
    constexpr std::array widths{85.f,75.f,70.f,77.f,80.f,98.f};
    constexpr float total=std::accumulate(widths.begin(),widths.end(),0.f);
    const float gap=narrow()?5.f:7.f;
    const auto available=play().left-margin()-gap*widths.size();
    const auto scale=std::clamp(available/total,0.f,1.f);
    const auto left=margin()+gap*index+scale*std::accumulate(widths.begin(),widths.begin()+index,0.f);
    return {left,height-45,left+scale*widths[index],height-14};
  }
  ViewRect data() const {return utility_button(0);}
  ViewRect file_upload() const {return utility_button(1);}
  ViewRect controls() const {return utility_button(2);}
  ViewRect config() const {return utility_button(3);}
  ViewRect logs() const {return utility_button(4);}
  ViewRect big_picture_button() const {return utility_button(5);}
  ViewRect brand() const {return {margin(),16,margin()+216,96};}
  ViewRect language_choice(size_t index) const {
    const auto left=width-margin()-112+float(index)*40;
    return {left,16,left+32,44};
  }
  ViewRect hidden_games() const {
    const auto left=language_choice(0).left-36;
    return {left,16,left+28,44};
  }
  ViewRect theme_button() const {
    const auto right=hidden_games().left-6;
    return {right-28,16,right,44};
  }
  ViewRect update_badge() const {
    const auto right=theme_button().left-6;
    return {right-24,16,right,44};
  }
  ViewRect spelunkomp() const {
    const auto left=brand().right+12;
    return {left,16,left+102,44};
  }
  ViewRect theme_hint() const {
    return {brand().right+6,20,update_badge().left-4,44};
  }
  ViewRect project_link(std::wstring_view url) const {
    const bool arcade=!url.empty() && url!=cave::launcher::kSdojRecompProject;
    const float status_width=arcade?168.f:124.f;
    const float link_width=arcade?275.f:202.f;
    const auto right=play().left-18;
    const auto left=margin()+(right-margin()>=status_width+link_width?status_width:0);
    return {left,height-80,std::min(left+link_width,right),height-64};
  }
  ViewRect focus_button(int slot) const {
    switch(slot) {
    case 4:return config(); case 5:return logs(); case 6:return data();
    case kThemeFocus:return theme_button();
    case kSpelunkompFocus:return spelunkomp();
    case 7:return file_upload(); case 8:return play(); case 13:return controls(); case 14:return hidden_games(); case 15:return update_badge();
    default:return big_picture_button();
    }
  }
  int footer_button_at(float x,float y) const;
  ViewRect fullscreen() const {const auto r=play();return {r.left,r.top-33,r.right,r.top-5};}
  ViewRect nickname() const {const auto right=width-margin();return {right-263,66,right-73,96};}
  ViewRect nickname_label() const {const auto r=nickname();return {r.left-80,r.top+7,r.left-6,r.bottom};}
  ViewRect save() const {const auto right=width-margin();return {right-62,66,right,96};}
};
inline bool Inside(ViewRect r,float x,float y) {return x>=r.left && x<r.right && y>=r.top && y<r.bottom;}
inline ViewRect LayoutSdojSwitch(ViewRect card) {
  const auto right=card.right-8.f;
  const auto top=card.bottom-25.f;
  // Keep room for the complete English title on the narrowest cover card.
  const auto width=std::clamp((card.right-card.left)-138.f,46.f,52.f);
  return {right-width,top,right,top+16};
}
inline ViewRect LayoutProjectIcon(ViewRect card) {
  const auto left=card.right-31.f;
  const auto top=card.bottom-66.f;
  return {left,top,left+22,top+22};
}
inline int Layout::footer_button_at(float x,float y) const {
  for(int slot:{6,7,13,4,5,9,8})if(Inside(focus_button(slot),x,y))return slot;
  return -1;
}
struct CardDrag {
  size_t game{};
  ViewRect rectangle{};
  std::optional<ViewRect> insertion;
};
}
