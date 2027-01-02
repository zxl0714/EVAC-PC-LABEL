#include "sdoj_init.h"
#include <rex/runtime.h>
#include <rex/system/xmemory.h>
#include <cstdint>
#include <cstring>

#if !defined(SDOJ_TITLE_UPDATE) || !SDOJ_TITLE_UPDATE
namespace {
using Word = std::uint32_t;
constexpr Word stride = 92;
constexpr Word tracks = 11; // SELECT, five stages, three bosses, CLEAR, ENDING
constexpr Word rows = tracks + 4; // ALL, tracks, spacer, default, exit
constexpr Word all_id = 65; // MUSIC SELECT help, outside the native save range 66..85
constexpr Word one = 0x3f800000, two = 0x40000000;
constexpr Word text = rows * stride;
constexpr char labels[] = "ALL\0ALL (MIXED)\0???";
constexpr Word hidden_label = text + sizeof("ALL\0ALL (MIXED)");
// Reuse this guest allocation for the lifetime of the title, like the
// original static rows. No pointers to host memory enter guest structures.
Word table{};

bool active(std::uint8_t* base, Word menu) {
    return table && menu && REX_LOAD_U32(menu + 28) == table &&
           REX_LOAD_U32(menu + 8) == rows;
}
void summarize(std::uint8_t* base) {
    const Word first = REX_LOAD_U32(table + stride + 32);
    bool mixed = false;
    for (Word i = 2; i <= tracks; ++i)
        mixed |= REX_LOAD_U32(table + i * stride + 32) != first;
    // In mixed state the cursor starts between the two choices, so left
    // always selects Original and right always selects Xbox 360.
    REX_STORE_U32(table + 16, mixed ? two : one);
    REX_STORE_U32(table + 32, mixed ? one : first);
}
}

void SdojMusicRows(PPCContext& ctx, std::uint8_t* base) {
    const auto src = ctx.r5.u32;
    if (ctx.r6.u32 != 8 || REX_LOAD_U32(ctx.r31.u32 + 24) != 3) return;
    for (Word i = 0; i < 5; ++i)
        if (REX_LOAD_U32(src + stride*i + 4) != 67+i) return;
    if (!table) table = rex::Runtime::instance()->memory()->SystemHeapAlloc(text + sizeof(labels));
    if (!table) return;
    for (Word i = 0; i <= tracks; ++i) {
        const auto row = table + i*stride;
        std::memcpy(base + row, base + src, stride);
        REX_STORE_U32(row + 4, i ? 65+i : all_id);
    }
    std::memcpy(base + table + (tracks+1)*stride, base + src + 5*stride, 3*stride);
    std::memcpy(base + table + text, labels, sizeof(labels));
    ctx.r5.u64 = table;
    ctx.r6.u64 = rows;
}

void SdojMusicLoaded(PPCContext& ctx, std::uint8_t* base) {
    if (active(base, REX_LOAD_U32(ctx.r31.u32 + 20))) summarize(base);
}

void SdojMusicChanged(PPCContext& ctx, std::uint8_t* base) {
    const auto menu = REX_LOAD_U32(ctx.r30.u32 + 20);
    if (!active(base, menu) || ctx.r3.u32 != 3) return;
    if (REX_LOAD_U32(menu + 4) == 0) {
        const auto value = REX_LOAD_U32(table + 32);
        if (value == one && REX_LOAD_U32(table + 16) == two) return;
        for (Word i = 1; i <= tracks; ++i)
            REX_STORE_U32(table + i*stride + 32, value ? one : 0);
    }
    summarize(base);
}

// Route only the synthetic row through the game's SELECT text renderer.
// Keep its actual ID outside the saved range, including on menu exit.
void SdojMusicLabelId(PPCContext& ctx, std::uint8_t*) {
    if (!table) return;
    if (ctx.r30.u32 == table) ctx.r11.u64 = 66;
    // The renderer keeps the FINAL-BOSS label in r19. Leave slot 74 intact.
    if (ctx.r30.u32 == table + 9*stride && ctx.r11.u32 == 74)
        ctx.r19.u64 = table + hidden_label;
}
void SdojMusicLabel(PPCContext& ctx, std::uint8_t* base) {
    if (table && ctx.r30.u32 == table)
        ctx.r3.u64 = table + text + (REX_LOAD_U32(table + 16) == two ? 4 : 0);
}
void SdojMusicChoices(PPCContext& ctx, std::uint8_t* base) {
    if (table && ctx.r30.u32 == table && REX_LOAD_U32(table + 16) != two)
        ctx.r11.u64 = 66;
}
#endif
