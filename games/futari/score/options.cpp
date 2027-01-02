#include "options.h"
#include "../training/floor.h"
#include "futari_init.h"
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmodule.h>
#include <atomic>
#include <string_view>

#include "../menu_language.h"
#include <fstream>

namespace {
std::filesystem::path profilePath;
std::atomic<bool> extended{false};
constexpr unsigned optionId = 7; // The original Extra Setting entries use IDs 0..6.
constexpr unsigned rowSize = 80;
constexpr unsigned scoreRow = 6;

void setOption(bool value) {
    if (extended.exchange(value) == value || profilePath.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(profilePath, ec);
    if (!(std::ofstream(profilePath / "ultra-score.txt") << (value ? "Extended" : "Original") << '\n'))
        REXLOG_WARN("Futari: could not save the Ultra score limit");
}

template<size_t N>
void caption(uint8_t* base, uint32_t row, const char (&text)[N]) {
    // Inline Xbox basic_string (allocator, 16 bytes of text, size, capacity).
    static_assert(N <= 16);
    for (unsigned i = 0; i < N; ++i) REX_STORE_U8(row + 4 + i, text[i]);
    REX_STORE_U32(row + 20, N - 1);
}
}

void futari::score::loadOption(const std::filesystem::path& profile) {
    profilePath = profile;
    std::string value;
    std::ifstream(profile / "ultra-score.txt") >> value;
    extended = value == "Extended";
}

// Overlays can also be loaded by a standalone host without the menu.
extern "C"
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
const std::filesystem::path::value_type* FutariExtendedScoreProfile() {
    return extended && !profilePath.empty() ? profilePath.c_str() : nullptr;
}

void FutariScoreMenu(PPCContext& ctx, uint8_t* base) {
    auto* kernel = rex::Runtime::instance()->kernel_state();
    if (!kernel->GetModule(R"(game:\media\Module\reco_normal.xex)", true) &&
        !kernel->GetModule(R"(game:\media\Module\reco_abnormal.xex)", true)) return;
    // Reuse the separator above Default Setting. Give the row its own vector
    // through the game's descriptor copier while the two choices are still live.
    const auto rows = REX_LOAD_U32(ctx.r23.u32 + 324);
    const auto row = rows + scoreRow * rowSize;
    if (!rows || REX_LOAD_U32(row + 24) != 15) return;
    auto call = ctx;
    call.r3.u64 = row + 56;
    call.r4.u64 = ctx.r1.u32 + 80;
    call.r5.u64 = 2;
    sub_821B6BD0(call, base);
    const auto choices = REX_LOAD_U32(row + 68);
    if (!choices || REX_LOAD_U32(choices + 24) != 15 || REX_LOAD_U32(choices + rowSize + 24) != 15) return;
    caption(base, choices, "Original");
    caption(base, choices + rowSize, "Extended");
    caption(base, row, "Ultra Score Cap");
    REX_STORE_U32(row + 28, optionId);
    REX_STORE_U32(row + 32, REX_LOAD_U32(row - rowSize + 32));
    REX_STORE_U32(row + 36, REX_LOAD_U32(row - rowSize + 36));
    REX_STORE_U32(row + 40, extended.load() ? 1 : 0);
    REX_STORE_U32(row + 44, -9999);
}

void FutariScoreOption(PPCContext& ctx, uint8_t* base) {
    if (ctx.r4.u32 == optionId) setOption(REX_LOAD_U32(ctx.r1.u32 + 128) == 1);
}

void FutariScoreDefaults(PPCContext& ctx, uint8_t* base) {
    const auto row = REX_LOAD_U32(ctx.r26.u32 + 324) + scoreRow * rowSize;
    if (REX_LOAD_U32(row + 28) != optionId) return;
    REX_STORE_U32(row + 40, 0);
    REX_STORE_U32(row + 44, -9999);
    setOption(false);
}

// Black Label Training. Keep this preference in the host only, never in a
// guest save, replay or the 44-byte Training settings block.
namespace {
constexpr unsigned floorId = 18;
thread_local uint32_t floorHelpWidget = 0;
constexpr unsigned floorRow = 9;
using futari::training::levels;
std::atomic<uint32_t> floorLevel{0};

uint32_t trainingRow(uint8_t* base, uint32_t menu) {
    const auto rows = REX_LOAD_U32(menu + 324);
    if (!rows || REX_LOAD_U32(menu + 328) != rows + 13 * rowSize) return 0;
    return rows + floorRow * rowSize;
}
}

extern "C"
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
uint32_t FutariTrainingFloorLevel() { return floorLevel.load(); }

void FutariTrainingMenu(PPCContext& ctx, uint8_t* base) {
    // Only the Black Label constructor uses the 13-row table at sp+880.
    const auto row = trainingRow(base, ctx.r31.u32);
    if (!row || REX_LOAD_U32(row + 28) != uint32_t(-199) || REX_LOAD_U32(row + 24) != 15) return;
    auto copy = ctx;
    copy.r3.u64 = row + 56;
    // Copy the ten Stage entries while their descriptors are still live.
    copy.r4.u64 = ctx.r1.u32 + 80;
    copy.r5.u64 = levels;
    sub_821B6BD0(copy, base);
    const auto choices = REX_LOAD_U32(row + 68);
    if (!choices || REX_LOAD_U32(row + 72) - choices != levels * rowSize) return;
    for (unsigned i = 0; i < levels; ++i)
        if (REX_LOAD_U32(choices + i * rowSize + 24) != 15) return;
    caption(base, choices, "Off");
    for (unsigned i = 1; i < levels; ++i) {
        const char label[] = {static_cast<char>('0' + i), '0', '0', 'K', 0};
        caption(base, choices + i * rowSize, label);
    }
    caption(base, row, "Total Floor");
    REX_STORE_U32(row + 28, floorId);
}

void FutariTrainingRefresh(PPCContext& ctx, uint8_t* base) {
    const auto menu = ctx.r29.u32;
    const auto row = trainingRow(base, menu);
    if (!row) return;
    const auto id = REX_LOAD_U32(row + 28);
    if (id != floorId && (id != uint32_t(-199) || !REX_LOAD_U32(row + 68) ||
        REX_LOAD_U32(row + 72) - REX_LOAD_U32(row + 68) != levels * rowSize)) return;
    const bool original = REX_LOAD_U8(menu + 370) == 0;
    floorHelpWidget = original ? REX_LOAD_U32(menu + 128) : 0;
    // Training caches labels and values in different widget arrays. Its
    // label setter consumes the inline string, so restore the caption below.
    const auto labels = REX_LOAD_U32(menu + 264);
    if (labels && REX_LOAD_U32(menu + 268) >= labels + 4 * (floorRow + 1)) {
        auto call = ctx;
        call.r3.u64 = REX_LOAD_U32(labels + 4 * floorRow);
        call.r4.u64 = row;
        if (original) caption(base, row, "Total Floor");
        else caption(base, row, "");
        if (call.r3.u32) sub_821AFBE0(call, base);
    }
    if (original) caption(base, row, "Total Floor");
    else caption(base, row, "");
    REX_STORE_U32(row + 28, original ? floorId : uint32_t(-199));
    REX_STORE_U32(row + 32, original ? 8 : 0);
    REX_STORE_U32(row + 36, original ? 3 : 0);
    REX_STORE_U32(row + 40, original ? floorLevel.load() : 20);
    REX_STORE_U32(row + 44, -9999);
}

void FutariTrainingChange(PPCContext& ctx, uint8_t* base) {
    if (ctx.r11.u32 != floorId || ctx.r10.u32 != trainingRow(base, ctx.r31.u32) ||
        REX_LOAD_U8(ctx.r31.u32 + 370) != 0) return;
    const auto level = REX_LOAD_U32(ctx.r1.u32 + 128);
    if (level < levels) floorLevel = level;
}

// The stock help lookup has no entry for our row. Fill its still-empty
// temporary before the guest copies it to the widget and releases it.
void FutariTrainingHelp(PPCContext& ctx, uint8_t* base) {
    if (ctx.r22.u32 != floorId || !floorHelpWidget || ctx.r25.u32 != floorHelpWidget) return;
    const auto temp = ctx.r1.u32 + 80;
    if (REX_LOAD_U32(temp + 20) || REX_LOAD_U32(temp + 24) != 15) return;
    constexpr std::string_view english = "Total gems cannot drop below this value.";
    constexpr std::string_view japanese = "総琥珀数が設定値を下回らなくなります。";
    // Reuse the expired lookup temporaries in this 704-byte stack frame.
    static_assert(english.size() < 96 && japanese.size() < 96);
    const auto text = futari::menu::enabled ? english : japanese;
    const auto scratch = ctx.r1.u32 + 112;
    for (size_t i = 0; i < text.size(); ++i) REX_STORE_U8(scratch + i, text[i]);
    REX_STORE_U8(scratch + text.size(), 0);
    auto call = ctx;
    call.r3.u64 = temp;
    call.r4.u64 = scratch;
    call.r5.u64 = text.size();
    sub_82060368(call, base);
}
