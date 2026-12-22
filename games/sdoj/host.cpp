#include "sdoj_init.h"
#include "english_menu.h"
#include <rex/runtime.h>
#include "build_metadata.h"
#include "host.h"
#include "community/sdoj_service.h"
#include "latency/frame_delay.h"
#include "performance/native_wait.h"
#include "performance/boot_read.h"
#include "diagnostics/test_pad.h"
#include <rex/cvar.h>
#include <rex/ui/window.h>
#include <rex/system/kernel_state.h>
#include "guest_layout.h"
#include <rex/system/xam/user_profile.h>
#include <stdexcept>
#include <chrono>
#include "performance/replay_wake.h"

REXCVAR_DEFINE_STRING(sdoj_community_test_endpoint,"","Diagnostics","Explicit loopback-only SDOJ integration test provider")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(sdoj_test_pad_file,"","Diagnostics","Explicit offline test pad command file; empty disables")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
sdoj::performance::BootRead boot_read;
using BootClock = std::chrono::steady_clock;
BootClock::time_point replay_start, batch_start;
unsigned repeats{}, slots{}, frames{};
std::uint32_t last_slot{~0u};
sdoj::performance::ReplayWake replay_wake;
thread_local sdoj::performance::ReplayWake::Window worker_window;
}

void SdojSystemReadDelay(PPCContext& ctx, std::uint8_t* base) {
    const auto object = ctx.r30.u32;
    if (boot_read.System(object, ctx.r11.u32, [&](unsigned offset) { return REX_LOAD_U32(object + offset); })) {
        ctx.r11.u64 = sdoj::performance::BootRead::shortened;
        REXLOG_INFO("SDOJ_BOOT shortened system read notice");
    }
}

void SdojReplayCheckDelay(PPCContext& ctx, std::uint8_t* base) {
    const auto object = ctx.r31.u32;
    if (boot_read.Replay(object, ctx.r11.u32, [&](unsigned offset) { return REX_LOAD_U32(object + offset); })) {
        ctx.r11.u64 = sdoj::performance::BootRead::shortened;
        replay_start = BootClock::now();
        replay_wake.Start(object);
        REXLOG_INFO("SDOJ_BOOT shortened replay check notice");
    }
}

bool SdojReplayWorkerPoll(PPCRegister& delay, PPCRegister& object) {
    auto ms = delay.u32;
    const bool service = replay_wake.Wake(worker_window, object.u32, ms);
    if (ms != delay.u32) delay.u64 = ms;
    return service;
}

bool SdojReplayWorkerDone(PPCRegister& object) {
    return replay_wake.Done(worker_window, object.u32);
}

bool SdojContinueReplayCheck(PPCContext& ctx, std::uint8_t* base) {
    using Step = sdoj::performance::BootRead::Step;
    if (!boot_read.Scanning()) return false;
    auto read = [&](unsigned offset) { return REX_LOAD_U32(ctx.r31.u32 + offset); };
    const auto step = boot_read.AfterCheck(ctx.r31.u32, read);
    if (step == Step::Stop) {
        replay_wake.Stop();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(BootClock::now()-replay_start);
        REXLOG_INFO("SDOJ_BOOT replay check ended elapsed_ms={} frames={} slots={}", ms.count(), frames, slots);
        return false;
    }
    if (!repeats) {
        ++frames;
        batch_start = BootClock::now();
    }
    if (read(7152) == 10 && read(7156) < 4 && read(7160) < 20) {
        const auto slot = read(7156)*20 + read(7160);
        if (slot != last_slot) {
            ++slots;
            last_slot = slot;
            REXLOG_DEBUG("SDOJ_BOOT slot={} frame={}", slot, frames);
        }
    }
    auto defer = [] { repeats = 0; return false; };
    if (step == Step::NextFrame || repeats >= 16) return defer();
    const auto deadline = batch_start + std::chrono::milliseconds(2);
    if (step == Step::Poll && !replay_wake.ServiceUntil(deadline)) return defer();
    if (BootClock::now() >= deadline) return defer();
    ++repeats;
    return true;
}

class SdojApp final : public cave::xbox360::CollectionApp {
public:
    using CollectionApp::CollectionApp;
    static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& context) {
        auto build = sdoj::kBuildIdentity;
        if constexpr (sdoj::kTitleUpdate) build.data_variant = "disc-tu101";
        return std::unique_ptr<SdojApp>(new SdojApp(context,"sdoj",PPCImageConfig,build));
    }
private:
    void OnGameSetup() override {
        if constexpr (!sdoj::kTitleUpdate) {
            if (run().settings.english_translation) sdoj::menu::Install(*runtime()->memory());
        }
        const auto test_endpoint=rex::cvar::GetFlagByName("sdoj_community_test_endpoint");
        if(!test_endpoint.empty()) {
            if(!test_endpoint.starts_with("http://127.0.0.1:"))
                throw std::runtime_error("SDOJ development provider requires an explicit loopback endpoint");
            test_community_=std::make_shared<sdoj::SdojCommunity>(test_endpoint,run().settings.nickname,run().source_build);
            runtime()->kernel_state()->user_profile()->ConfigureCommunityProfile(
                run().settings.nickname,true,NativeNickname(run().settings.nickname));
            rex::system::xam::SetCommunityService(test_community_);
            REXLOG_WARN("SDOJ development community provider enabled; loopback only, capability acceptance remains pending");
        } else if(rex::cvar::GetFlagByName("sdoj_native_trace")=="true") {
            // Explicit development run only: expose the native menu paths so
            // their ABI can be observed. There is no provider or HTTP traffic;
            // native requests report unavailable until the adapter is ready.
            runtime()->kernel_state()->user_profile()->ConfigureCommunityProfile(
                run().settings.nickname,true,run().settings.nickname);
            REXLOG_WARN("SDOJ_NATIVE development trace: diagnostic Live sign-in; no provider, no HTTP; not an online acceptance run");
        }
    }
    void OnGameStop() override {
        sdoj::performance::StopNativeWait();
        sdoj::latency::Stop();
        if(test_community_) {
            if(runtime() && runtime()->kernel_state())rex::system::xam::CancelCommunityIo(runtime()->kernel_state());
            rex::system::xam::SetCommunityService({});test_community_->Stop();test_community_.reset();
        }
    }
    void OnGamePreSetup(rex::RuntimeConfig& config) override {
        boot_read.Configure(!sdoj::kTitleUpdate && run().settings.fast_save_reads);
        sdoj::performance::StartNativeWait();
        sdoj::latency::Configure(run().settings.sdoj_frame_delay);
        const auto pad_file=rex::cvar::GetFlagByName("sdoj_test_pad_file");
        if(!pad_file.empty()) {
            if(run().settings.community_enabled)
                throw std::runtime_error("SDOJ test pad requires community.enabled=false");
            sdoj::diagnostics::AddTestPad(config,std::filesystem::u8path(pad_file),
                [this] {
                    // Use the normal close path, which stops the guest before
                    // teardown. Quitting the UI loop alone leaves it running.
                    app_context().CallInUIThreadDeferred([this] {
                        if (auto* target=window()) {
                            rex::ui::UIEvent event(target);
                            if (static_cast<rex::ui::WindowListener*>(this)->OnCloseRequested(event))
                                target->RequestClose();
                        }
                    });
                });
        }
        // This game's UI uses texture descriptors tagged kInvalidTexture.
        // Keep the existing GPU compatibility path local to this title.
        if (!rex::cvar::SetFlagByName("gpu_allow_invalid_fetch_constants","true"))
            throw std::runtime_error("Cannot enable SDOJ texture compatibility");
        REXLOG_INFO("SDOJ graphics compatibility: allow_invalid_fetch_constants=true");
    }
    // Normal launches use the shared INI and the game's own service namespace.
    std::shared_ptr<rex::system::xam::CommunityService> CreateCommunity() override {
        return std::make_shared<sdoj::SdojCommunity>(run().settings.endpoint,run().settings.nickname,run().source_build);
    }
    std::string NativeNickname(std::string name) override {return cave::community::NativeLegacyName(name);}
    std::shared_ptr<sdoj::SdojCommunity> test_community_;
};
REX_DEFINE_APP(sdoj, SdojApp::Create)
