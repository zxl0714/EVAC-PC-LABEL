#pragma once
#include "launcher/game_library.h"
#include "launcher/window_size.h"
#include "launcher/view_rect.h"
#include <numeric>
#include <optional>
#include "launcher/sdoj_project.h"

namespace cave::launcher {
inline constexpr int kThemeFocus=17;
inline constexpr int kSideFocus=13;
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
    return {right-(narrow()?150.f:176.f),height-85,right,height-35};
  }
  ViewRect brand() const {return {margin(),16,margin()+216,96};}
  ViewRect tool(int position) const {
    const auto right=width-margin()-position*42.f;
    return {right-34,15,right,49};
  }
  ViewRect settings_button() const {return tool(0);}
  ViewRect language_button() const {return tool(1);}
  ViewRect side_button() const {return tool(2);}
  ViewRect hidden_games() const {return tool(3);}
  ViewRect theme_button() const {return tool(4);}
  ViewRect big_picture_button() const {return tool(5);}
  ViewRect update_badge() const {return tool(6);}
  ViewRect theme_hint() const {
    return {brand().right+6,20,update_badge().left-4,44};
  }
  ViewRect project_link(std::wstring_view url) const {
    const bool arcade=!url.empty() && url!=cave::launcher::kSdojRecompProject;
    const float status_width=arcade?168.f:124.f;
    const float link_width=arcade?275.f:202.f;
    const auto right=play().left-18;
    const auto left=margin()+(right-margin()>=status_width+link_width?status_width:0);
    return {left,height-60,std::min(left+link_width,right),height-39};
  }
  ViewRect focus_button(int slot) const {
    switch(slot) {
    case 4:return settings_button();
    case 10:return language_button();
    case kThemeFocus:return theme_button();
    case kSideFocus:return side_button();
    case 8:return play(); case 14:return hidden_games(); case 15:return update_badge();
    default:return big_picture_button();
    }
  }
  int footer_button_at(float x,float y) const;
  ViewRect fullscreen() const {const auto r=play();return {r.left,r.top-33,r.right,r.top-5};}
  ViewRect nickname() const {const auto right=width-margin();return {right-263,66,right-73,96};}
  ViewRect nickname_label() const {const auto r=nickname();return {r.left-91,r.top,r.left-7,r.bottom};}
  ViewRect save() const {const auto right=width-margin();return {right-62,66,right,96};}
};
inline bool Inside(ViewRect r,float x,float y) {return x>=r.left && x<r.right && y>=r.top && y<r.bottom;}
inline ViewRect LayoutDetails(ViewRect card) {
  return {card.right-68,card.bottom-30,card.right-8,card.bottom-5};
}
inline ViewRect LayoutVersion(ViewRect card) {
  const auto details=LayoutDetails(card);
  // Leave room for both update dots beside Details.
  return {card.left+8,details.top,std::min(card.left+104,details.left-22),details.bottom};
}
inline ViewRect LayoutProjectIcon(ViewRect card) {
  return {card.right-34,card.bottom-68,card.right-8,card.bottom-42};
}
inline int Layout::footer_button_at(float x,float y) const {
  for(int slot:{4,10,kSideFocus,14,kThemeFocus,9,8})if(Inside(focus_button(slot),x,y))return slot;
  return -1;
}
struct CardDrag {
  size_t game{};
  ViewRect rectangle{};
  std::optional<ViewRect> insertion;
};
}
