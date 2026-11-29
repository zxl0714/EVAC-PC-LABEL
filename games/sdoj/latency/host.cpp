#include "../../../backends/xbox360/platform/module_symbols.h"
#include "frame_delay.h"
#include "../guest_layout.h"
#include <rex/ppc.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <atomic>
#include <utility>
#include <stdexcept>

namespace {
// Look up only an already-loaded guest module. On Linux hold its loader
// reference for the duration of the call, including concurrent guest unload.
template<class Function,class... Args>
void CallLoaded(const char* name,const char* symbol,Args&&... args) {
#ifdef _WIN32
    const auto module=GetModuleHandleA(name);
    const auto function=module?reinterpret_cast<Function>(GetProcAddress(module,symbol)):nullptr;
#else
    struct Reference {
        void* value;
        ~Reference(){if(value)dlclose(value);}
    } module{dlopen(name,RTLD_NOLOAD|RTLD_NOW)};
    const auto function=module.value?reinterpret_cast<Function>(dlsym(module.value,symbol)):nullptr;
#endif
    if(function)function(std::forward<Args>(args)...);
}
std::atomic<unsigned> requested{3};
std::atomic<bool> running{};
std::atomic<unsigned> timeouts{};
}
REXCVAR_DEFINE_BOOL(sdoj_frame_delay_trace, false, "Diagnostics", "Trace bounded SDOJ Frame Delay requests and input-prefix receipts")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace sdoj::latency {
void Configure(unsigned mode) {
    if (mode > 3) throw std::runtime_error("SDOJ Frame Delay must be 0, 1, 2 or 3");
    timeouts.store(0, std::memory_order_relaxed);
    requested.store(mode, std::memory_order_relaxed);
    running.store(true, std::memory_order_release);
    REXLOG_INFO("SDOJ_FRAME_DELAY requested={} effective_policy={} policy={} restart_to_change=true",
        mode, mode, mode == 3 ? "original" : mode == 2 ? "balanced" : mode == 1 ? "low" : "low_post_swap");
}
void Stop() {
    running.store(false, std::memory_order_release);
    // Modules may still have an interrupted native swap to settle. Stop new
    // work without unloading a PE or erasing its successful late-call receipt.
    using StopModule = void (*)();
    for (const auto* name : {kNormalModule, kArrangeModule})
        CallLoaded<StopModule>(name,"SdojFrameDelayStop");
}
}
extern "C" CAVE_MODULE_EXPORT unsigned SdojFrameDelayPolicy() {
    if (!running.load(std::memory_order_acquire)) return 3;
    const auto mode = requested.load(std::memory_order_relaxed);
    if (mode <= 1) return timeouts.load(std::memory_order_acquire) >= 3 ? 2 : 1;
    return mode;
}
extern "C" CAVE_MODULE_EXPORT unsigned SdojFrameDelayRequested() { return requested.load(); }
bool sdoj::latency::WaitAfterSwap() {
    return requested.load(std::memory_order_relaxed) == 0 && SdojFrameDelayPolicy() == 1;
}
extern "C" CAVE_MODULE_EXPORT bool SdojFrameDelayTrace() { return REXCVAR_GET(sdoj_frame_delay_trace); }
extern "C" CAVE_MODULE_EXPORT void SdojFrameDelayTimeout() {
    const auto total = timeouts.fetch_add(1, std::memory_order_acq_rel) + 1;
    REXLOG_WARN("SDOJ_FRAME_DELAY completion_timeout={} actual={} action={} config_unchanged=true",
        total, total >= 3 ? "balanced" : "draining", total >= 3 ? "drain_and_latch_balanced_until_process_exit" : "drain_before_next_request");
}
void SdojDelayAdvance(PPCContext& ctx, std::uint8_t* base) {
    // Keep forwarding after a process-wide downgrade until an already-started
    // module request has drained. Otherwise its writer would remain suppressed.
    if (!running.load(std::memory_order_acquire) || requested.load(std::memory_order_relaxed)>1) return;
    std::uint32_t selection;
    std::memcpy(&selection, base + ctx.r31.u32 + sdoj::kGameplaySelectionOffset, sizeof(selection));
    const auto name=__builtin_bswap32(selection)==2?sdoj::kArrangeModule:sdoj::kNormalModule;
    using Advance = void (*)(PPCContext&, std::uint8_t*);
    CallLoaded<Advance>(name,"SdojFrameDelayAdvance",ctx,base);
}
