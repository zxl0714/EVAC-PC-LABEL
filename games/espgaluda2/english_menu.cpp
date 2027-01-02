#include "english_menu.h"
#include "espgaluda2_init.h"
#include <rex/system/xmemory.h>
#include <algorithm>
#include <bit>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

// The two presentation entry points and glyph metrics follow the research in
// https://github.com/cerroverb/espgaluda2-recomp/blob/main/src/translation.cpp
// Keep the game's original pointers and strings intact. In particular, the
// replay save state machine uses the identity of its progress dialog.
namespace {
struct Entry {
    uint32_t address, fingerprint;
    std::string_view text;
};
constexpr Entry entries[] = {
#include "english_menu.inc"
};
static_assert(std::is_sorted(std::begin(entries),std::end(entries),
    [](const Entry& a,const Entry& b){return a.address<b.address;}));

struct Run {
    uint32_t offset;
    int x;
    bool button;
};
struct Line {
    int width{};
    std::vector<Run> runs;
};
struct Message {
    uint32_t address;
    std::vector<Line> lines;
};
// Built once, before the title starts. The guest strings are immutable so a
// second draw cannot overwrite another call's text or scratch storage.
std::vector<Message> messages;
uint32_t strings{};

const Message* Lookup(uint32_t address) {
    if (!strings) return nullptr;
    auto it=std::lower_bound(messages.begin(),messages.end(),address,
        [](const Message& m,uint32_t value){return m.address<value;});
    return it!=messages.end() && it->address==address ? &*it : nullptr;
}

Message Prepare(const Entry& entry,std::string& pool) {
    Message m{entry.address,{}};
    m.lines.emplace_back();
    auto text=entry.text;
    while (!text.empty()) {
        auto& line=m.lines.back();
        const char c=text.front();
        if (c=='\n' || c==' ') {
            if (c=='\n') m.lines.emplace_back();
            else line.width+=16;
            text.remove_prefix(1);
            continue;
        }
        const bool button=c=='\a' || c=='\b';
        const auto word=text.substr(0,button ? 1 : text.find_first_of(" \n\a\b"));
        line.runs.push_back({static_cast<uint32_t>(pool.size()),line.width,button});
        pool.append(word);
        pool.push_back('\0');
        for (char ch:word) line.width+=button ? 33 : (ch==',' || ch=='.' ? 15 : 17);
        text.remove_prefix(word.size());
    }
    return m;
}

void WriteFloat(uint8_t* base,uint32_t address,float value) {
    REX_STORE_U32(address,std::bit_cast<uint32_t>(value));
}
} // namespace

void espgaluda2::menu::Install(rex::memory::Memory& memory) {
    std::string pool;
    std::vector<Message> prepared;
    for (const auto& entry:entries) {
        const auto* source=memory.virtual_membase()+entry.address;
        uint32_t hash=2166136261u;
        size_t i=0;
        for (;i<512 && source[i];++i) hash=(hash^source[i])*16777619u;
        if (i<512 && hash==entry.fingerprint) prepared.push_back(Prepare(entry,pool));
    }
    if (pool.empty()) return;
    const auto address=memory.SystemHeapAlloc(static_cast<uint32_t>(pool.size()));
    if (!address) return;
    std::memcpy(memory.virtual_membase()+address,pool.data(),pool.size());
    messages=std::move(prepared);
    strings=address;
}

// Original ABI: r4 text, r5 widths, r6 capacity, r7 maximum width.
REX_EXTERN(sub_820A15A0) {
    const auto* msg=Lookup(ctx.r4.u32);
    if (!msg) return __imp__sub_820A15A0(ctx,base);
    int widest=0;
    uint32_t i=0;
    for (const auto& line:msg->lines) {
        if (ctx.r5.u32 && i<ctx.r6.u32) WriteFloat(base,ctx.r5.u32+i*4,float(line.width));
        widest=std::max(widest,line.width);
        ++i;
    }
    if (ctx.r7.u32) WriteFloat(base,ctx.r7.u32,float(widest));
    ctx.f1.f64=33.0*i;
}

REX_EXTERN(sub_820A16A8) {
    const auto* msg=Lookup(ctx.r6.u32);
    if (!msg) return __imp__sub_820A16A8(ctx,base);
    const uint32_t pen=REX_LOAD_U32(ctx.r1.u32+84);
    const uint32_t ended=REX_LOAD_U32(ctx.r1.u32+92);
    const auto flags=ctx.r9.u32;
    double x=0,y=ctx.f2.f64;
    for (const auto& line:msg->lines) {
        x=ctx.f1.f64;
        if (!flags || (flags&1)) {
            if (&line!=&msg->lines.front()) x+=ctx.f4.f64;
        } else if (ctx.r8.u32) {
            const auto remaining=ctx.f3.f64-line.width;
            if (flags&2) x+=remaining/2;
            else if (flags&4) x+=remaining;
        }
        for (const auto& run:line.runs) {
            PPCContext draw=ctx;
            draw.f1.f64=x+run.x;
            draw.f2.f64=y;
            draw.r6.u64=strings+run.offset;
            if (run.button) {
                draw.r8.u64=0;
                draw.r9.u64=1;
                __imp__sub_820A16A8(draw,base);
            } else {
                draw.r7.u64=0xFF808080u;
                draw.r8.u64=ctx.r10.u32;
                sub_820A27A0(draw,base);
            }
        }
        x+=line.width;
        y+=33;
    }
    if (pen) WriteFloat(base,pen,float(x));
    if (ended) REX_STORE_U32(ended,0);
    ctx.f1.f64=y-33;
}
