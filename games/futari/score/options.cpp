#include "options.h"
#include "futari_init.h"
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmodule.h>
#include <atomic>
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
