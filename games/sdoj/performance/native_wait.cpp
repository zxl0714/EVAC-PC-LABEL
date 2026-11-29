#include "../../../backends/xbox360/platform/module_symbols.h"
#include "native_wait.h"
#include "../guest_layout.h"
#include "word_wait.h"
#include "../latency/frame_delay.h"
#include <rex/ppc.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/thread/guest_memory_wait.h>
#include <atomic>
#include <array>

REXCVAR_DEFINE_BOOL(sdoj_host_callback_wait, true, "SDOJ",
    "Park the original frame callback flag poll; false retains busy polling")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(sdoj_poll_callers, false, "Diagnostics",
    "Log bounded distinct native Sleep(0) call sites per thread")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(sdoj_host_tick_wait, true, "SDOJ",
    "Park the original module tick poll without changing frame delay")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
extern "C" CAVE_MODULE_EXPORT bool SdojNativeTickWaitEnabled() {
    return REXCVAR_GET(sdoj_host_tick_wait);
}

namespace {
std::atomic<bool> enabled{};
enum class SwapPhase { original, issuing_early, waiting_after_swap };
thread_local SwapPhase swap_phase{};
thread_local std::uint64_t early_swaps{};
std::atomic<void*> waiting_word{};
std::atomic<void*> pending_word{};
std::atomic<std::uint64_t> waits{}, notifications{};
sdoj::performance::WordWait callback_wait, pending_wait;
std::atomic<unsigned> callback_timeouts{}, pending_timeouts{};
}
namespace sdoj::performance {
void StartNativeWait() {
    waiting_word.store(nullptr, std::memory_order_release);
    pending_word.store(nullptr, std::memory_order_release);
    waits = 0; notifications = 0;
    callback_timeouts = 0; pending_timeouts = 0;
    callback_wait.Start(); pending_wait.Start();
    enabled.store(REXCVAR_GET(sdoj_host_callback_wait), std::memory_order_release);
    REXLOG_INFO("SDOJ_CALLBACK_WAIT enabled={} original_flag={:08X} original_policy=unchanged",
        enabled.load(), sdoj::kCallbackFlag);
}
void StopNativeWait() {
    enabled.store(false, std::memory_order_release);
    if (auto* word = waiting_word.load(std::memory_order_acquire))
        rex::thread::NotifyGuestMemoryWord(word);
    if (auto* word = pending_word.load(std::memory_order_acquire))
        rex::thread::NotifyGuestMemoryWord(word);
    REXLOG_INFO("SDOJ_CALLBACK_WAIT stopped waits={} notifications={} callback_timeouts={} pending_timeouts={}",
        waits.load(), notifications.load(), callback_timeouts.load(), pending_timeouts.load());
}
}
// The hooks precede the two original Sleep(0) loops. Neither the callback flag
// stores nor the native drain, time-budget and frame-delay logic are replaced.
void SdojWaitCallback(PPCContext&, std::uint8_t* base) {
    if (!enabled.load(std::memory_order_acquire)) return;
    auto* word = reinterpret_cast<volatile std::uint32_t*>(base + sdoj::kCallbackFlag);
    const auto stored = *word;
    if (!stored) return;
    auto* address = const_cast<std::uint32_t*>(word);
    waiting_word.store(address, std::memory_order_release);
    if (!enabled.load(std::memory_order_acquire)) return;
    waits.fetch_add(1, std::memory_order_relaxed);
    if (!callback_wait.Wait(address, stored) && callback_timeouts.fetch_add(1) == 0)
        REXLOG_WARN("SDOJ_CALLBACK_WAIT fallback=original_poll reason=bounded_wait_failed recovery=next_original_producer");
}
bool SdojBeginFrameWait(PPCContext& ctx, std::uint8_t* base) {
    if (swap_phase == SwapPhase::original && enabled.load(std::memory_order_acquire) &&
        sdoj::latency::WaitAfterSwap()) {
        // Queue the swap behind this frame's draws. The original callback,
        // GPU drain and budget checks still run before releasing its buffers.
        swap_phase = SwapPhase::issuing_early;
        return true;
    }
    SdojWaitCallback(ctx, base);
    return false;
}

bool SdojResumeFrameWait(PPCContext&, std::uint8_t*) {
    if (swap_phase != SwapPhase::issuing_early) return false;
    swap_phase = SwapPhase::waiting_after_swap;
    if (++early_swaps % 600 == 1)
        REXLOG_INFO("SDOJ_FRAME_DELAY callback_after_swap_frames={}", early_swaps);
    return true;
}

bool SdojSwapAlreadyIssued(PPCContext&, std::uint8_t*) {
    if (swap_phase != SwapPhase::waiting_after_swap) return false;
    swap_phase = SwapPhase::original;
    return true;
}
// Immediately AFTER the original callback's store of zero.
void SdojCallbackChanged(PPCContext&, std::uint8_t* base) {
    if (!enabled.load(std::memory_order_acquire)) return;
    notifications.fetch_add(1, std::memory_order_relaxed);
    callback_wait.Changed(base + sdoj::kCallbackFlag);
}
// The render-thread caller waits on vtable+68. Only the audited implementation
// is eligible for the active edition.
void SdojWaitPendingFrames(PPCContext& ctx, std::uint8_t* base) {
    if (!enabled.load(std::memory_order_acquire)) return;
    const auto load = [base](std::uint32_t address) {
        return __builtin_bswap32(*reinterpret_cast<volatile std::uint32_t*>(base + address));
    };
    if (load(load(ctx.r27.u32) + 68) != sdoj::kPendingFramesCallback) return;
    auto* word = reinterpret_cast<volatile std::uint32_t*>(base + sdoj::kCallbackFlag + 4);
    const auto stored = *word;
    if (!stored) return;
    auto* address = const_cast<std::uint32_t*>(word);
    pending_word.store(address, std::memory_order_release);
    if (!enabled.load(std::memory_order_acquire)) return;
    waits.fetch_add(1, std::memory_order_relaxed);
    if (!pending_wait.Wait(address, stored) && pending_timeouts.fetch_add(1) == 0)
        REXLOG_WARN("SDOJ_CALLBACK_WAIT fallback=original_poll reason=pending_wait_failed recovery=next_original_producer");
}
// After decrement AND the original nonnegative clamp, before releasing its lock.
void SdojPendingFramesChanged(PPCContext&, std::uint8_t* base) {
    if (!enabled.load(std::memory_order_acquire)) return;
    notifications.fetch_add(1, std::memory_order_relaxed);
    pending_wait.Changed(base + sdoj::kCallbackFlag + 4);
}
void SdojPollCaller(PPCContext& ctx, std::uint8_t*) {
    if (!REXCVAR_GET(sdoj_poll_callers) || ctx.r3.u32 != 0) return;
    thread_local std::array<std::uint32_t, 16> seen{};
    thread_local std::size_t count{};
    for (std::size_t i = 0; i < count; ++i) if (seen[i] == ctx.lr) return;
    if (count == seen.size()) return;
    seen[count++] = static_cast<std::uint32_t>(ctx.lr);
    REXLOG_INFO("SDOJ_POLL_CALLER return={:08X} r31={:08X} r30={:08X} r29={:08X} r28={:08X}",
        ctx.lr, ctx.r31.u32, ctx.r30.u32, ctx.r29.u32, ctx.r28.u32);
}
