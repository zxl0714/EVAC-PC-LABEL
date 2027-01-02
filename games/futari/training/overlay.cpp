#include "futari_init.h"
#include "floor.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
uint32_t selectedLevel() {
    using Query = uint32_t (*)();
#ifdef _WIN32
    static auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(nullptr), "FutariTrainingFloorLevel"));
#else
    static auto query = reinterpret_cast<Query>(dlsym(RTLD_DEFAULT, "FutariTrainingFloorLevel"));
#endif
    return query ? query() : 0;
}

// The two kiniro modules use the same layout, with different global addresses.
// Validate both the session type and the player slot on every write.
void clampTotal(uint8_t* base, uint32_t player) {
    constexpr uint32_t session = FUTARI_TRAINING_SESSION;
    if (player != session + 1700 && player != session + 1916) return;
    const auto level = selectedLevel();
    if (!level) return;
    const auto value = REX_LOAD_U32(player + 184);
    const auto next = futari::training::total(level, REX_LOAD_U32(session + 2136),
                                              REX_LOAD_U32(session + 84), value);
    if (next != value) REX_STORE_U32(player + 184, next);
}
}

// After Training copies the initial values, before the game samples rank.
void FutariTrainingStart(PPCContext& ctx, uint8_t* base) {
    clampTotal(base, ctx.r31.u32 + 1700);
    clampTotal(base, ctx.r31.u32 + 1916);
}
void FutariTrainingMiss(PPCContext& ctx, uint8_t* base) { clampTotal(base, ctx.r3.u32); }
void FutariTrainingBomb(PPCContext& ctx, uint8_t* base) { clampTotal(base, ctx.r3.u32); }
void FutariTrainingBombTick(PPCContext& ctx, uint8_t* base) { clampTotal(base, ctx.r11.u32); }
void FutariTrainingDecay(PPCContext& ctx, uint8_t* base) { clampTotal(base, ctx.r31.u32); }
