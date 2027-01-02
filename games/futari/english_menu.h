#pragma once
#include "futari_init.h"
#include <algorithm>
#include <cstring>
#include <string_view>

namespace futari::menu {
inline bool enabled=false;
struct Label {
    std::uint32_t fingerprint, size;
    std::string_view text;
};
// UTF-8. The original font maps Greek letters to controller icons.
inline constexpr Label labels[] = {
#include "english_menu.inc"
};
static_assert([] {
    std::uint32_t previous=0;
    for (const auto& item:labels) {
        if (item.fingerprint<=previous || item.text.size()>item.size) return false;
        previous=item.fingerprint;
    }
    return true;
}());
}

// The title resolves StringTable keys to a fresh guest string. Change only
// the result, preserving its capacity, allocator and inline storage mode.
REX_EXTERN(sub_821CCF40) {
    __imp__sub_821CCF40(ctx,base);
    using namespace futari::menu;
    if (!enabled) return;
    const auto result=ctx.r3.u32;
    const auto size=REX_LOAD_U32(result+20);
    const auto capacity=REX_LOAD_U32(result+24);
    if (!size || size>1024 || size>capacity) return;
    auto* data=base+(capacity>=16 ? REX_LOAD_U32(result+4) : result+4);
    std::uint32_t h=2166136261u;
    for (std::uint32_t i=0;i<size;++i) h=(h^data[i])*16777619u;
    const auto it=std::lower_bound(std::begin(labels),std::end(labels),h,
        [](const Label& l,std::uint32_t value){return l.fingerprint<value;});
    if (it==std::end(labels) || it->fingerprint!=h || it->size!=size) return;
    std::memcpy(data,it->text.data(),it->text.size());
    data[it->text.size()]=0;
    REX_STORE_U32(result+20,static_cast<std::uint32_t>(it->text.size()));
}
