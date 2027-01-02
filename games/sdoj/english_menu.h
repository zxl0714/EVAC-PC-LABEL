#pragma once
#include "sdoj_init.h"
#include <rex/system/xmemory.h>
#include <map>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace sdoj::menu {
struct Label {
    std::uint32_t address, fingerprint, size;
    std::string_view text;
};
inline constexpr Label labels[] = {
#include "english_menu.inc"
};
struct Run { std::uint32_t offset; int x,y; bool icon; };
struct Message { std::vector<Run> runs; };
inline std::map<std::string,Message,std::less<>> messages;
inline std::uint32_t strings{};

inline void Install(rex::memory::Memory& memory) {
    messages.clear();
    strings=0;
    std::string pool;
    // The title copies and concatenates some labels (notably Challenge
    // confirmations). Match the original bytes without changing the guest
    // strings, their addresses or the game's scroll and layout calculations.
    std::map<std::uint32_t,std::string> originals;
    for (const auto& item:labels) {
        const auto* p=memory.virtual_membase()+item.address;
        std::uint32_t h=2166136261u;
        for (std::uint32_t i=0;i<item.size;++i) h=(h^p[i])*16777619u;
        if (h!=item.fingerprint || p[item.size]) continue;
        originals.emplace(item.address,std::string(reinterpret_cast<const char*>(p),item.size));
    }
    auto prepare=[&](const std::string& key,std::string_view text) {
        Message m;
        int x=0,y=0;
        while(!text.empty()) {
            char c=text.front();
            if (c=='\n') { x=0; y+=32; text.remove_prefix(1); continue; }
            if (c==' ') { x+=12; text.remove_prefix(1); continue; }
            const bool icon=c=='\a' || c=='\b' || c=='@';
            const auto word=text.substr(0,icon ? (c=='@'?2:1) : text.find_first_of(" @\n\a\b"));
            m.runs.push_back({static_cast<std::uint32_t>(pool.size()),x,y,icon});
            pool.append(word);
            pool.push_back(0);
            x+=icon ? 32 : 16*int(word.size());
            text.remove_prefix(word.size());
        }
        messages.emplace(key,std::move(m));
    };
    for(const auto& item:labels) {
        const auto it=originals.find(item.address);
        if(it==originals.end()) continue;
        prepare(it->second,item.text);
        if(item.address!=0x820b56ec && item.address!=0x820b5724 &&
           (item.address<0x820ba1f4 || item.address>0x820ba3d0)) continue;
        for(const auto& title:labels) {
            if(item.address<0x820b5800) {
                if(title.address<0x820b5814 || title.address>0x820b6370 ||
                   title.size>24 || title.text.ends_with('.')) continue;
            } else if(title.address<0x820b9ad8 || title.address>0x820ba1e8 ||
                      title.text.ends_with('.')) continue;
            const auto name=originals.find(title.address);
            if(name==originals.end()) continue;
            const auto combined=std::string(title.text)+"\n"+std::string(item.text.substr(item.text.starts_with(": ")?2:0));
            prepare(name->second+"\n"+it->second,combined);
            prepare(name->second+it->second,combined);
        }
    }
    if(pool.empty()) return;
    strings=memory.SystemHeapAlloc(static_cast<std::uint32_t>(pool.size()));
    if(strings) std::memcpy(memory.virtual_membase()+strings,pool.data(),pool.size());
}
}

#if !defined(SDOJ_TITLE_UPDATE) || !SDOJ_TITLE_UPDATE
// The native Latin renderer accepts an extra pitch, shifts the position,
// layer, text and color over one register, and has two extra stack slots.
REX_EXTERN(sub_8215CAA8) {
    using namespace sdoj::menu;
    if(!strings) return __imp__sub_8215CAA8(ctx,base);
    const auto* p=reinterpret_cast<const char*>(base+ctx.r7.u32);
    std::size_t n=0;
    while(n<256 && p[n]) ++n;
    const auto it=messages.find(std::string_view(p,n));
    if(it==messages.end()) return __imp__sub_8215CAA8(ctx,base);
    const auto sp=ctx.r1.u32;
    const auto pitch=REX_LOAD_U32(sp+84), graphics=REX_LOAD_U32(sp+92),last=REX_LOAD_U32(sp+100);
    for(const auto& run:it->second.runs) {
        PPCContext draw=ctx;
        if(run.icon) {
            draw.r4.s64=ctx.r4.s32+run.x;
            draw.r5.s64=ctx.r5.s32+run.y;
            draw.r7.u64=strings+run.offset;
            __imp__sub_8215CAA8(draw,base);
        } else {
            draw.r4.u64=0;
            draw.r5.s64=ctx.r4.s32+run.x;
            draw.r6.s64=ctx.r5.s32+run.y;
            draw.r7=ctx.r6;
            draw.r8.u64=strings+run.offset;
            draw.r9=ctx.r8;
            REX_STORE_U32(sp+84,16);
            REX_STORE_U32(sp+92,0);
            REX_STORE_U32(sp+100,graphics);
            sub_8215DEE0(draw,base);
            REX_STORE_U32(sp+84,pitch);
            REX_STORE_U32(sp+92,graphics);
            REX_STORE_U32(sp+100,last);
        }
    }
    ctx.r3.u64=1;
}
#endif
