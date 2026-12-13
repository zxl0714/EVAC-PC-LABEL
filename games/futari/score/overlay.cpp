#include "futari_init.h"
#include "score.h"
#include <filesystem>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
using namespace futari::score;
using Path = std::filesystem::path;

// Each Ver. 1.5 overlay has its own game thread and local ranking table.
Run run;
Rankings today;
Rankings allTime;
Path rankFile;
constexpr unsigned bankSize = Rankings::count * 16;

Rankings::Keys keys(uint8_t* base, uint32_t packed) {
    Rankings::Keys result{};
    for (unsigned i = 0; i < result.size(); ++i) {
        const auto row = packed + 16 * i;
        if (!Rankings::valid(i) || REX_LOAD_U32(row) != originalLimit) continue;
        // Score is fixed. The remaining ten meaningful bytes contain the
        // player's initials, character, shot, stage and run flags. Ignore padding.
        uint64_t hash = 14695981039346656037ull;
        for (unsigned j = 4; j < 14; ++j)
            hash = (hash ^ REX_LOAD_U8(row + j)) * 1099511628211ull;
        result[i] = hash;
    }
    return result;
}

void load(uint8_t* base, uint32_t packed) {
    using Profile = const Path::value_type* (*)();
#ifdef _WIN32
    static const auto profile = reinterpret_cast<Profile>(
        GetProcAddress(GetModuleHandleW(nullptr), "FutariExtendedScoreProfile"));
#else
    static const auto profile = reinterpret_cast<Profile>(dlsym(RTLD_DEFAULT, "FutariExtendedScoreProfile"));
#endif
    rankFile.clear();
    allTime = {};
    const auto* dir = profile ? profile() : nullptr;
    if (!dir) return;
    rankFile = Path(dir) / "ultra-" FUTARI_SCORE_MODULE ".txt";
    std::ifstream in(rankFile);
    if (in) allTime.read(in, keys(base, packed + bankSize));
}

uint64_t playerScore(uint8_t* base, uint32_t player, uint32_t native) {
    return run.total(REX_LOAD_U8(player + 1), native);
}

// All six native sprite loops divide by one billion first. Supply that digit
// and the dividend together. The guest's following mullw/subf produces the
// exact nine-digit remainder even across 2^32, then normal drawing resumes.
void digit(PPCContext& ctx, PPCRegister& dividend, PPCRegister& quotient, uint64_t full) {
    if (full <= originalLimit) return;
    dividend.u64 = full;
    quotient.u64 = full / billions;
    ctx.cr0.compare<int32_t>(quotient.s32, 0, ctx.xer);
}

void hud(PPCContext& ctx, uint8_t* base, uint32_t player, PPCRegister& dividend, PPCRegister& quotient) {
    if (ctx.r31.u32 == billions && dividend.u32 == originalLimit)
        digit(ctx, dividend, quotient, playerScore(base, player, dividend.u32));
}
}

void FutariScoreSession(PPCContext& ctx, uint8_t* base) {
    run = {};
    load(base, ctx.r8.u32);
    // Difficulty selection can occur after session initialization.
    run.best = *std::max_element(allTime.scores.begin(), allTime.scores.end());
}

void FutariScoreReset(PPCContext& ctx, uint8_t* base) {
    run.reset(REX_LOAD_U8(ctx.r3.u32 + 1));
}

void FutariScoreAdd(PPCContext& ctx, uint8_t* base) {
    // After the game's eligibility checks, immediately before its 32-bit store.
    if (rankFile.empty()) return;
    const auto player = ctx.r31.u32;
    if (REX_LOAD_U32(REX_LOAD_U32(player + 128) + 84) != ultra) return;
    ctx.r11.u64 = run.add(REX_LOAD_U8(player + 1), ctx.r29.u32, ctx.r4.u32);
}

void FutariScoreResult(PPCContext& ctx, uint8_t* base) {
    // The winner comparison, result and replay header already use 64 bits.
    ctx.r10.u64 = playerScore(base, ctx.r31.u32, ctx.r10.u32);
}

void FutariScorePlayer(PPCContext& ctx, uint8_t* base) {
    hud(ctx, base, ctx.r22.u32, ctx.r29, ctx.r30);
}
void FutariScoreLeft(PPCContext& ctx, uint8_t* base) {
    hud(ctx, base, ctx.r18.u32, ctx.r24, ctx.r30);
}
void FutariScoreRight(PPCContext& ctx, uint8_t* base) {
    hud(ctx, base, ctx.r18.u32, ctx.r24, ctx.r29);
}
void FutariScoreBest(PPCContext& ctx, uint8_t* base) {
    if (ctx.r30.u32 == billions && ctx.r29.u32 == originalLimit && REX_LOAD_U32(ctx.r22.u32 + 84) == ultra)
        digit(ctx, ctx.r29, ctx.r28, run.best);
}
void FutariScoreName(PPCContext& ctx, uint8_t* base) {
    if (ctx.r31.u32 != billions || ctx.r28.u32 != originalLimit) return;
    // Name entry iterates two 2912-byte records, starting at object + 36.
    const auto first = REX_LOAD_U32(ctx.r1.u32 + 160 + 96) + 36;
    const auto offset = ctx.r20.u32 - first;
    if (offset == 0 || offset == 2912) digit(ctx, ctx.r28, ctx.r30, run.total(offset / 2912, ctx.r28.u32));
}

void FutariScoreCompare(PPCContext& ctx, uint8_t* base) {
    if (ctx.r6.u32 != originalLimit || ctx.r8.u32 != originalLimit) return;
    const auto slot = ctx.r10.u32 / 36 + ctx.r9.u32;
    if (playerScore(base, ctx.r31.u32, ctx.r6.u32) > today.get(slot, ctx.r8.u32))
        --ctx.r8.u64; // Break only a capped tie in the original unsigned comparison.
}

void FutariScoreInsert(PPCContext& ctx, uint8_t* base) {
    if (rankFile.empty()) return;
    const auto slot = ctx.r10.u32 / 36 + ctx.r9.u32;
    if (!Rankings::valid(slot)) return;
    const auto full = playerScore(base, ctx.r31.u32, ctx.r6.u32);
    today.insert(slot, full);
}

void FutariScoreTodayReset(PPCContext&, uint8_t*) {
    today = {};
}

// The second packed bank is the all-time list. It is ranked separately after
// name entry, and its position need not match the one on today's board.
void FutariScoreAllCompare(PPCContext& ctx, uint8_t* base) {
    if (ctx.r9.u32 != originalLimit || ctx.r10.u32 != originalLimit) return;
    const auto slot = ctx.r29.u32 * Rankings::depth + ctx.r30.u32;
    const auto full = run.total(REX_LOAD_U8(ctx.r25.u32 + 4), ctx.r9.u32);
    if (full > allTime.get(slot, ctx.r10.u32)) --ctx.r10.u64;
}

void FutariScoreAllInsert(PPCContext& ctx, uint8_t* base) {
    if (rankFile.empty()) return;
    const auto slot = ctx.r29.u32 * Rankings::depth + ctx.r30.u32;
    if (!Rankings::valid(slot)) return;
    const auto full = run.total(REX_LOAD_U8(ctx.r25.u32 + 4), REX_LOAD_U32(ctx.r25.u32));
    if (full <= originalLimit) return;
    allTime.insert(slot, full);
    std::ofstream out(rankFile);
    allTime.write(out, keys(base, ctx.r26.u32));
    out.close();
    if (!out) REXLOG_WARN("Futari: could not save extended Ultra rankings");
}

void FutariScoreLoad(PPCContext& ctx, uint8_t* base) {
    // Rankings can be opened before the first run.
    load(base, ctx.r28.u32);
}

void FutariScoreRead(PPCContext& ctx, uint8_t* base) {
    if (ctx.r3.u32 != originalLimit || ctx.r23.u32 >= Rankings::depth || rankFile.empty()) return;
    const auto row = ctx.r25.u32;
    const auto& ranks = (REX_LOAD_U16(row + 22) & 1) ? today : allTime;
    const auto board = REX_LOAD_U16(row + 16);
    ctx.r3.u64 = ranks.get(board * Rankings::depth + ctx.r23.u32, ctx.r3.u32);
}
void FutariScoreRank(PPCContext& ctx, uint8_t*) {
    if (ctx.r31.u32 == billions) digit(ctx, ctx.r28, ctx.r30, ctx.r28.u64);
}
