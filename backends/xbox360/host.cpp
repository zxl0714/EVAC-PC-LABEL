#include "host.h"
#include "diagnostics/crash_reporter.h"
#include "input/configured_input.h"
#include "input/guide.h"
#include <algorithm>
#include "common/catalogue.h"
#ifdef _WIN32
#include "common/window_geometry.h"
#include "common/windows_fullscreen_cursor.h"
#include "common/windows_drive.h"
#include <rex/ui/d3d12/adapter_info.h>
#else
#include "input/game_exit_linux.h"
#include <clocale>
#include <cstdlib>
#include <rex/input/guest_input_frame.h>
#endif
#include <chrono>
#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/input/input_system.h>
#include <rex/system/gpu_plugin.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xex_module.h>
#include <rex/system/user_module.h>
#include <rex/system/xmemory.h>
#include <rex/system/xam/user_profile.h>
#include <rex/ui/keybinds.h>
#include <cstdio>
#include <stdexcept>

REXCVAR_DEFINE_STRING(project_root,"","Collection","Compatibility alias for collection_root")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(collection_root,"","Collection","Collection/package root")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(game_id,"","Collection","Selected game ID; must match the compiled program")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(launch_contract,"1","Collection","Collection launch contract version")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(xbox360_gpu,"auto","Host","Xbox 360 graphics backend: auto, d3d12, or vulkan")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(host_timer_precision,true,"Host","Request a scoped 1 ms Windows timer period while running")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace cave::xbox360 {
namespace fs=std::filesystem;
namespace {
void Flag(const char* key,const std::string& value) {
    if (!rex::cvar::SetFlagByName(key,value)) throw std::runtime_error(std::string("Cannot apply runtime option: ")+key);
}
fs::path FindRoot() {
    auto requested=rex::cvar::GetFlagByName("collection_root");
    if (requested.empty()) requested=rex::cvar::GetFlagByName("project_root");
    if (!requested.empty()) return fs::canonical(cave::FromUtf8(requested));
    auto candidate=rex::filesystem::GetExecutableFolder();
    for (int level=0;level<5 && !candidate.empty();++level,candidate=candidate.parent_path())
        if (fs::is_regular_file(candidate/"user-data/config.ini") || fs::is_regular_file(candidate/"config.ini") ||
            fs::is_regular_file(candidate/"games/catalogue.json") || fs::is_regular_file(candidate/"EVAC PC LABEL") ||
            fs::is_regular_file(candidate/"evac-pc-label"))
            return fs::canonical(candidate);
    throw std::runtime_error("Cannot find collection root; specify --collection_root");
}
class Shortcuts final : public rex::ui::WindowInputListener {
public:
    Shortcuts(rex::ui::Window* window,cave::Binding guide):window_(window),guide_(std::move(guide)) {
        window_->AddInputListener(this,128);
        window_->SetCursorAutoHideDelayMs(2000);
        ApplyCursorVisibility();
    }
    ~Shortcuts() override {window_->RemoveInputListener(this);}
    void OnKeyDown(rex::ui::KeyEvent& event) override {
        if (event.is_handled() || event.prev_state()) return;
        using Key=rex::ui::VirtualKey;
        if (std::ranges::find(guide_.keys,static_cast<std::uint16_t>(event.virtual_key()))!=guide_.keys.end()) {
            Guide::Change();
            REXLOG_INFO("Xbox Guide notification: open={}",Guide::Active());
            event.set_handled(true);
            return;
        }
        if (event.virtual_key()==Key::kF11 || (event.virtual_key()==Key::kReturn && event.is_alt_pressed())) {
            window_->SetFullscreen(!window_->IsFullscreen());
            ApplyCursorVisibility();
            REXLOG_INFO("DISPLAY fullscreen={} persistence=this-run-only",window_->IsFullscreen());
            event.set_handled(true);
        } else if (event.virtual_key()==Key::kF8) {
#ifdef _WIN32
            LARGE_INTEGER now{};QueryPerformanceCounter(&now);
            REXLOG_INFO("USER_MARKER key=F8 qpc={}",now.QuadPart);
#else
            const auto now=std::chrono::steady_clock::now().time_since_epoch();
            REXLOG_INFO("USER_MARKER key=F8 monotonic_us={}",std::chrono::duration_cast<std::chrono::microseconds>(now).count());
#endif
            rex::FlushLogging();event.set_handled(true);
        }
    }
private:
    void ApplyCursorVisibility() {
        using Visibility=rex::ui::Window::CursorVisibility;
        window_->SetCursorVisibility(window_->IsFullscreen()?Visibility::kAutoHidden:Visibility::kVisible);
    }
    rex::ui::Window* window_;
    cave::Binding guide_;
};
}
CollectionApp::CollectionApp(rex::ui::WindowedAppContext& context,std::string_view game,
                             rex::PPCImageInfo image,BuildIdentity build)
    :ReXApp(context,game,image),game_(game),build_(build) {
#ifndef _WIN32
    // Xlib uses the process character locale when SDL publishes the Japanese window title.
    std::setlocale(LC_CTYPE, "C.UTF-8");
#endif
    if (build_.game!=game_) throw std::runtime_error("Compiled metadata belongs to another game");
}
CollectionApp::~CollectionApp()=default;
bool CollectionApp::SetupEnvironment() {
    try {
        const auto selected=REXCVAR_GET(game_id);
        if ((!selected.empty() && selected!=game_) || REXCVAR_GET(launch_contract)!="1")
            throw std::runtime_error("Unsupported game ID or launch contract");
        const auto profile=rex::cvar::GetFlagByName("user_data_root");
        const auto data=rex::cvar::GetFlagByName("game_data_root");
        root_=FindRoot();
        run_=PrepareRun(root_,build_,profile.empty()?fs::path{}:cave::FromUtf8(profile),
                        data.empty()?fs::path{}:cave::FromUtf8(data));
        Flag("log_file",cave::Utf8(run_->directory/"game.log"));
        Flag("log_level",run_->settings.log_level);
        Flag("log_async_file","true");Flag("log_flush_interval","2");Flag("log_max_files","3");
        Flag("fullscreen",run_->settings.fullscreen?"true":"false");
        Flag("window_width",std::to_string(run_->settings.window_width));
        Flag("window_height",std::to_string(run_->settings.window_height));
        Flag("guide_button","true");
        Flag("mnk_mode","false");Flag("allow_game_relative_writes","false");
        Flag("audio_master_volume",std::to_string(run_->settings.volume));
        const auto mappings=rex::filesystem::GetExecutableFolder()/"gamecontrollerdb.txt";
        Flag("hid_mappings_file",fs::is_regular_file(mappings)?cave::Utf8(mappings):"");
        return ReXApp::SetupEnvironment();
    } catch (const std::exception& error) {
        REXLOG_ERROR("Startup refused: {}",error.what());
        std::fprintf(stderr,"Startup refused: %s\n",error.what());
        if (run_) {try {RecordStartupError(*run_,error.what());} catch (...) {}}
        else if (!root_.empty()) {try {RecordEarlyStartupError(root_,game_,error.what());} catch (...) {}}
        return false;
    }
}
void CollectionApp::OnConfigurePaths(rex::PathConfig& paths) {
    paths.game_data_root=run_->paths.data;paths.user_data_root=run_->profile;
    paths.cache_root=run_->paths.cache;paths.metadata_root=run_->profile/"metadata";
    paths.update_data_root.clear();paths.config_path.clear(); // Never read/save a second TOML.
}
void CollectionApp::OnPostInitLogging() {
#ifdef _WIN32
    const bool requested=REXCVAR_GET(host_timer_precision);
    if (requested) timer_resolution_.Enable();
    REXLOG_INFO("HOST_TIMING timer_period_ms=1 requested={} active={} guest_clock_scale=unchanged",requested,timer_resolution_.Active());
    if (!StartCrashReporter(run_->directory,game_,run_->source_build))
        throw std::runtime_error("Cannot start the crash writer; check runtime files");
#endif
    REXLOG_INFO("Collection diagnostics ready; game={} report={} configuration=root-INI community={}",
        game_,cave::Utf8(run_->directory),run_->settings.community_enabled?"configured":"disabled");
}
void CollectionApp::OnPreSetup(rex::RuntimeConfig& config) {
    const auto backend=REXCVAR_GET(xbox360_gpu);
    if (backend!="auto" && backend!="d3d12" && backend!="vulkan")
        throw std::runtime_error("xbox360_gpu must be auto, d3d12, or vulkan");
    config.gpu_plugin="xenos";
    std::string selected=backend;
    if (backend=="auto") {
#ifdef _WIN32
        selected="d3d12";
        if (const auto adapter=rex::ui::d3d12::QuerySelectedAdapter()) {
            REXLOG_INFO("Xenos DXGI selection vendor={:04X} device={:04X} luid={:016X}",
                        adapter->vendor,adapter->device,adapter->luid);
            if (adapter->vendor==0x1002 && adapter->device==0x1638 && adapter->luid) {
                selected="vulkan";
                Flag("vulkan_adapter_luid",std::to_string(adapter->luid));
            } else if (adapter->vendor==0x0005 && adapter->device==0 && cave::RunningUnderWine()) {
                // DXVK reports Mesa llvmpipe as 0005:0000. VKD3D accepts presents
                // with a black image on this adapter; native Vulkan renders it.
                selected="vulkan";
            }
        }
#else
        selected="vulkan";
#endif
    }
    REXLOG_INFO("Xenos graphics backend requested={} selected={}",backend,selected);
    config.graphics=rex::system::LoadGpuPlugin(config.gpu_plugin,selected);
    if (selected=="vulkan" && run_->settings.vsync) {
        Flag("vulkan_allow_present_mode_immediate","false");
        Flag("vulkan_allow_present_mode_mailbox","false");
        Flag("vulkan_allow_present_mode_fifo_relaxed","false");
    }
#ifdef _WIN32
    if (backend=="auto" && selected=="vulkan") {
        // The SDK's presentation setup is idempotent. Try the device/presenter
        // before binding the guest MMIO or starting any command processor.
        if (!config.graphics || XFAILED(config.graphics->SetupPresentation(&app_context()))) {
            REXLOG_WARN("Xenos Vulkan initialization failed; retrying D3D12 on the selected DXGI adapter");
            config.graphics.reset();
            config.graphics=rex::system::LoadGpuPlugin(config.gpu_plugin,"d3d12");
        }
    }
#endif
    if (!config.graphics) throw std::runtime_error("Cannot load the Xenos GPU plugin for "+backend);
    Flag("vsync",run_->settings.vsync?"true":"false");
    // Count from the first controller poll. Reserve the end of the sequence
    // for the normal transition to the title screen. Never select a profile.
    const char* intro = game_=="futari" ? "575" : game_=="espgaluda2" ? "230" :
                        game_=="guwange" ? "235" : nullptr;
    if (intro && run_->settings.xbox360_fast_intro &&
        !rex::cvar::SetFlagByName("intro_vblanks",intro))
        REXLOG_WARN("This runtime does not support fast_intro. Keeping original logo timing.");
    if(!rex::cvar::SetFlagByName("fast_save_reads",run_->settings.fast_save_reads?"true":"false") &&
       run_->settings.fast_save_reads)
        REXLOG_WARN("This runtime does not support fast_save_reads. Keeping original storage timing.");
    Flag("amd_anti_lag",run_->settings.amd_anti_lag?"true":"false");
    Flag("xbox360_reflex",run_->settings.xbox360_reflex?"true":"false");
    const auto settings=run_->settings;
#ifdef __linux__
    const auto* late=std::getenv("EVAC_LATE_INPUT");
    const bool enable_late=late && std::string_view(late)=="1" &&
                           !settings.amd_anti_lag && !settings.xbox360_reflex &&
                           (game_=="futari" || (game_=="espgaluda2" && settings.g2_frame_delay==2));
    rex::input::EnableLateSampling(enable_late);
    REXLOG_INFO("EVAC_LATE_INPUT simulation_only=true active={}",enable_late);
#endif
    config.input_factory=[settings](bool tools) {return CreateConfiguredInput(settings,tools);};
    OnGamePreSetup(config);
}
void CollectionApp::OnCreateDialogs(rex::ui::ImGuiDrawer*) {
#ifdef _WIN32
    if(!window()->IsFullscreen())
        cave::FitGameWindow(static_cast<HWND>(window()->GetNativeWindowHandle()),
                            run_->settings.window_width,run_->settings.window_height);
#endif
    window()->SetTitle("EVAC PC LABEL — "+std::string(cave::FindGame(game_).DisplayName()));
    rex::ui::UnregisterBind("bind_settings");shortcuts_=std::make_unique<Shortcuts>(window(),
        cave::XboxGuideBinding(cave::Ini::Load(run_->directory/"config.ini"),game_));
#ifndef _WIN32
    exit_shortcut_ = LinuxGameExit::Attach(*window(), Ini::Load(run_->directory/"config.ini"), game_, [this] {
        auto* target = window();
        rex::ui::UIEvent event(target);
        if (static_cast<rex::ui::WindowListener*>(this)->OnCloseRequested(event)) target->RequestClose();
    });
#endif
}
void CollectionApp::OnPostLoadXexImage() {
    auto module=runtime()->kernel_state()->GetExecutableModule();
#ifdef _WIN32
    CrashModule("default.xex","main-loaded",reinterpret_cast<uint64_t>(runtime()->memory()->virtual_membase()),
                module->xex_module()->base_address(),module->xex_module()->image_size());
#else
    REXLOG_INFO("Loaded default.xex base={:08X} size={}",module->xex_module()->base_address(),module->xex_module()->image_size());
#endif
}
void CollectionApp::OnPostSetup() {
    if (run_->settings.community_enabled) {
        community_=CreateCommunity();
        if (!community_) throw std::runtime_error("Game community provider is unavailable");
        runtime()->kernel_state()->user_profile()->ConfigureCommunityProfile(run_->settings.nickname,true,NativeNickname(run_->settings.nickname));
        rex::system::xam::SetCommunityService(community_);
    } else if (!cave::FindGame(game_).community_supported) {
        runtime()->kernel_state()->user_profile()->ConfigureCommunityProfile(
            run_->settings.nickname,false,NativeNickname(run_->settings.nickname));
        REXLOG_INFO("Community unavailable for game={}; local profile only, no network worker",game_);
    }
    // Futari selects its profile in the original title-screen controller picker.
    if (game_ != "futari" && !run_->settings.swap_players && !run_->settings.solo_auto) {
        if (auto* input = dynamic_cast<rex::input::InputSystem*>(runtime()->input_system()))
            input->SelectPrimaryOnFirstStart();
    }
    game_started_=true;OnGameSetup();
    REXLOG_INFO("Host initialized; game={} full-screen={} vsync={} volume={} keyboard_slot=0 gamepad={}",
        game_,run_->settings.fullscreen,run_->settings.vsync,run_->settings.volume,run_->settings.gamepad_enabled);
}
void CollectionApp::StopGame() {
    if (community_) {
        if (runtime() && runtime()->kernel_state()) rex::system::xam::CancelCommunityIo(runtime()->kernel_state());
        rex::system::xam::SetCommunityService(nullptr);community_->Stop();community_.reset();
    }
    if (game_started_) {game_started_=false;OnGameStop();}
#ifdef _WIN32
    timer_resolution_.Reset();
#endif
}
void CollectionApp::OnShutdown() {
#ifndef _WIN32
    exit_shortcut_.reset();
#endif
    StopGame();shortcuts_.reset();
}
bool CollectionApp::OnWindowCloseRequested() {
    REXLOG_INFO("User requested close");StopGame();rex::FlushLogging();return true;
}
}
