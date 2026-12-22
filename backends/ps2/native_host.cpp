#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "native_host.h"
#include "common/death_label_host.h"
#include "machine_state.h"
#include "state_archive.h"
#include "state_menu.h"
#include "state_slots.h"
#include "startup_trace.h"
#include "host_input.h"
#include "gs_display.h"
#include "gs_command_queue.h"
#include "gs_completion_mailbox.h"
#include "gs_device_sink.h"
#include "gs_trace.h"
#include "ready_scanout.h"
#include "vif1_dma_worker.h"
#include "../ps4/input/keyboard_config.h"
#include "../ps4/input/sdl_gamepad.h"
#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#ifdef _WIN32
#include <Windows.h>
#include "../../common/windows_timer_resolution.h"
#include "../../tools/latency/test_pad.h"
#else
#include <glib.h>
#include "common/sdl_game_exit.h"
#endif
#include "../../common/virtual_key.h"
#include "common/settings.h"
#include "frame_trace.h"
#include <optional>
#include "input_trace.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <thread>

namespace cave::ps2 {
namespace {
using namespace std::chrono_literals;
class SharedQueue final : public GsCommandBackend {
    std::shared_ptr<GsCommandQueue> queue;
public:
    explicit SharedQueue(std::shared_ptr<GsCommandQueue> value):queue(std::move(value)){}
    void Initialize(std::span<const uint8_t> data) override{queue->Initialize(data);}
    void Reset() override{queue->Reset();}
    void Gif(GifPathId path,std::span<const uint8_t> data) override{queue->Gif(path,data);}
    void GifBurst(std::span<const GifTransferRange> ranges, std::span<const uint8_t> bytes) override {
        queue->GifBurst(ranges, bytes);
    }
    void Register(uint8_t reg,uint64_t value) override{queue->Register(reg,value);}
    void Image(const std::array<uint64_t,4>& setup,std::span<const uint8_t> data) override{queue->Image(setup,data);}
    size_t ReadFifo(std::span<uint8_t> data) override{return queue->ReadFifo(data);}
    void Snapshot(std::vector<uint8_t>& data) override{queue->Snapshot(data);}
    void WriteVram(size_t offset,std::span<const uint8_t> data) override{queue->WriteVram(offset,data);}
    void Frame(const GsFrame& frame) override{queue->Frame(frame);}
    bool TryFrame(const GsFrame& frame) override{return queue->TryFrame(frame);}
    GsCompletions CollectCompletions() override{return queue->CollectCompletions();}
    void AcknowledgeStatus(uint32_t mask) override{queue->AcknowledgeStatus(mask);}
    void AcknowledgeSignal() override{queue->AcknowledgeSignal();}
};
class Input final : public HostPadSource {
    kt::input::SdlGamepad gamepad;
    std::array<kt::input::KeyboardBindings,2> bindings{};
    std::array<bool,256> keys{};
    std::array<std::array<std::chrono::steady_clock::time_point,16>,2> until{};
    std::array<uint16_t,2> held{};
    std::mutex mutex;
    bool focused=false;
public:
    explicit Input(const NativeHostOptions& options) {
        // The established process-local test pad is opt-in and requires both
        // fresh diagnostic traces. It never sends Windows/controller input.
#ifdef _WIN32
        if(input_trace::Enabled() && evac_latency::Initialize())evac_latency::InitializeTestPad();
#endif
        bool swap_players=false,solo=false;unsigned shift=0;
        if(options.gameId.empty())
            bindings[0]=options.keyboardConfig.empty()?kt::input::DefaultKeyboardBindings():kt::input::LoadKeyboardConfig(options.keyboardConfig);
        else {
            const auto settings=LoadSettings(options.keyboardConfig,options.gameId);
            swap_players=settings.swap_players;solo=settings.solo_auto;shift=settings.stick_shift;
            constexpr std::array<uint32_t,16> masks{0x10,0x40,0x80,0x20,0x4000,0x2000,0x8000,0x1000,8,0x100000,0x400,0x800,0x100,0x200,2,4};
            for(size_t port=0;port<(solo?1:bindings.size());++port) {
                const auto& buttons=settings.Keyboard(port==1);
                for(size_t i=0;i<masks.size();++i)
                    for(const auto key:buttons[i].keys)bindings[port].at(key)|=masks[i];
            }
        }
        gamepad.Configure(options.gamepadEnabled,options.deadzone,swap_players,solo,shift);
        if (!options.gameId.empty()) gamepad.SelectPrimaryOnFirstPress();
        gamepad.Initialize();
    }
    uint16_t Key(unsigned key,bool down) {
        if(key>=keys.size())return 0;
        std::lock_guard lock(mutex);
        if(keys[key]==down)return 0;
        keys[key]=down;
        if (down && focused && (bindings[0][key] & kt::input::kPrimarySelectionButtons)) gamepad.PrimaryKeyboardPressed();
        const auto buttons=Ps2Buttons(bindings[0][key]|bindings[1][key]);
        input_trace::Record(input_trace::Kind::HostKey,0,key,buttons,down);
        const auto duration=down?DiagnosticTapMilliseconds():0;
        for(size_t port=0;port<bindings.size();++port) {
            const auto mask=Ps2Buttons(bindings[port][key]);
            if(!mask)continue;
            if(duration) {
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(duration);
                for(unsigned i=0;i<16;++i)if(mask&(1u<<i))until[port][i]=deadline;
                std::cerr<<"[ps2-pad-event] port="<<port<<" key="<<key<<" active=0x"<<std::hex<<mask<<std::dec<<" pulse_ms="<<duration<<'\n';
            }
        }
        held={};
        for(unsigned i=0;i<keys.size();++i)if(keys[i])
            for(size_t port=0;port<held.size();++port)held[port]|=Ps2Buttons(bindings[port][i]);
        return buttons;
    }
    void Focus(bool focus) {
        std::lock_guard lock(mutex);
        if(focused==focus)return;
        if(!focus){keys.fill(false);held={};until={};}
        focused=focus;
        gamepad.Focus(focus);
    }
    HostPadState Read(unsigned port) override {
        if(port>=held.size())return {};
        HostPadState state;
#ifdef _WIN32
        if(!port && evac_latency::test_pad) {
            const auto sample=evac_latency::ReadTestPad();
            constexpr std::array<uint16_t,16> masks{
                0x10,0x40,0x80,0x20,8,1,2,4,0x400,0x800,0,0,0x4000,0x2000,0x8000,0x1000};
            for(unsigned i=0;i<masks.size();++i)if(sample.buttons&(1u<<i))state.buttons|=masks[i];
            return state;
        }
#endif
        std::lock_guard lock(mutex);
        if(!focused)return {};
        state.buttons=held[port];
        if(DiagnosticTapMilliseconds()){
            const auto now=std::chrono::steady_clock::now();
            for(unsigned i=0;i<16;++i)if(now<until[port][i])state.buttons|=uint16_t(1u<<i);
        }
        const auto current=gamepad.Poll(port);
        state.buttons|=Ps2Buttons(current.buttons);
        state.axes={current.right_x,current.right_y,current.left_x,current.left_y};
        if(current.pending)gamepad.Acknowledge(current);
        return state;
    }
};
std::wstring Wide(const char* value) {
#ifdef _WIN32
    const int size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value,-1,nullptr,0);
    if(!size)throw std::invalid_argument("Invalid UTF-8 window title");
    std::wstring result(size,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value,-1,result.data(),size);
    result.pop_back();return result;
#else
    if (!g_utf8_validate(value,-1,nullptr)) throw std::invalid_argument("Invalid UTF-8 window title");
    std::wstring result;
    for (auto p=value; *p; p=g_utf8_next_char(p)) result.push_back(g_utf8_get_char(p));
    return result;
#endif
}
}
class NativeHost::Impl {
public:
#ifdef _WIN32
    cave::ScopedTimerResolution timerResolution;
#endif
    NativeHostOptions options;
    std::unique_ptr<GsDisplay> display;
    std::shared_ptr<GsCommandQueue> queue;
    std::shared_ptr<Input> input;
    StateMenu* activeMenu{};
    GameStateExtension* gameState{};
    struct ProgramRestore {
        StateSlots::SavedProgram state;
        unsigned slot{};
        std::string error;
    };
    std::optional<ProgramRestore> pendingProgram, previousProgram;
    bool pauseNewProgram{};
    std::atomic<bool> dispatcherReady{};
    std::function<bool()> parkAtMenu;
    std::function<void()> afterStateRestore;
    void WithGraphics(const std::function<void(GsDevice&)>& visit) {
        std::exception_ptr error;
        queue->RunOnConsumer([&] {
            try { visit(display->Device()); }
            catch (...) { error = std::current_exception(); }
        });
        if (error) std::rethrow_exception(error);
    }
    std::chrono::steady_clock::time_point nextInput{};
    uint64_t frames=0;
    uint64_t lastOffered=0;
    void Poll() {
        if(!input)return;
        const auto now=std::chrono::steady_clock::now();
        if(now<nextInput)return;
        nextInput=now+2ms;input->Focus(display->Focused());
    }
    ~Impl(){if(queue)queue->Close();if(input || options.existingPad)SetHostPadSource({});}
};
NativeHost::NativeHost():impl(std::make_unique<Impl>()){}
NativeHost::~NativeHost()=default;
float NativeHost::Volume() const {return impl->options.volume;}
unsigned NativeHost::StreamVolume() const {return impl->options.streamVolume;}
unsigned NativeHost::VoiceVolume() const {return impl->options.voiceVolume;}
void NativeHost::Configure(NativeHostOptions options) {
    if(impl->display)throw std::logic_error("Configure the PS2 host before initialization");
    if(options.width<320 || options.width>7680 || options.height<240 || options.height>4320)
        throw std::invalid_argument("Invalid PS2 host window size");
    if(bool(options.existingWindow)!=bool(options.closeEvent) || bool(options.existingWindow)!=bool(options.existingPad))
        throw std::invalid_argument("Borrowed PS2 input and window must be configured together");
    if(options.waitForBorrowedWindow && (!options.existingWindow || !options.firstVisibleField))
        throw std::invalid_argument("Parking requires a borrowed PS2 window and entry frame");
    impl->options=std::move(options);
}
void NativeHost::Initialize(const char* title) {
    StartupTrace("host-init-begin");
    if(impl->display)throw std::logic_error("PS2 host is already initialized");
#ifdef _WIN32
    // Window presets are physical client pixels, as in the other runtimes.
    // Set this before SDL or Vulkan creates any native window; desktop bitmap
    // scaling would otherwise enlarge 1280x720 to 1920x1080 at 150% DPI.
    if(!impl->options.existingWindow) {
        using SetDpiContext=BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if(const auto setDpi=reinterpret_cast<SetDpiContext>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetProcessDpiAwarenessContext")))
            setDpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        else SetProcessDPIAware();
    }
    // EE deadlines and the 2 ms input wake use timed condition variables.
    // The default Windows timer quantum can round both to about 15.6 ms.
    // Scope the request to this interactive host, including failed startup.
    if(impl->options.timerPrecision)impl->timerResolution.Enable();
    std::cerr<<"[ps2-host] timer_resolution_ms="<<(impl->timerResolution.Active()?1:0)<<'\n';
#endif
    auto input=impl->options.existingPad?nullptr:std::make_shared<Input>(impl->options);
    auto display=std::make_unique<GsDisplay>(impl->options.width,impl->options.height,Wide(title),impl->options.vsync,
        impl->options.reflex,impl->options.amdAntiLag,impl->options.existingWindow,impl->options.closeEvent,
        impl->options.presentation,impl->options.overlay);
#ifndef _WIN32
    if (!impl->options.existingWindow && !impl->options.gameId.empty() && !impl->options.keyboardConfig.empty()) {
        auto shortcut = std::make_shared<SdlGameExit>();
        shortcut->Configure(Ini::Load(impl->options.keyboardConfig), impl->options.gameId);
        if (shortcut->Enabled()) display->SetCloseShortcut([shortcut](const SDL_Event* event, bool focused) {
            return event ? shortcut->Event(*event, focused) : shortcut->PollController(focused);
        });
    }
#endif
    if(impl->options.firstVisibleField)display->PresentLoadingFrame();
    if(impl->options.trackFieldBlits)display->Device().EnableFieldBlitTracking();
    auto queue=std::make_shared<GsCommandQueue>(8u*1024u*1024u,2048,display->Device().Completions());
    display->SetKeyHandler([this,weak=std::weak_ptr<Input>(input)](unsigned key,bool down){
        if(key==cave::key::F1+7 && down)std::cerr<<"[ps2-marker] qpc_us="<<frame_trace::Stamp()<<'\n';
        if(auto owner=weak.lock()) {
            const auto buttons=owner->Key(key,down);
            if (impl->activeMenu) impl->activeMenu->Key(key,down,buttons);
        }
    });
    if(impl->options.fullscreen && !impl->options.existingWindow)display->ToggleFullscreen();
    impl->display=std::move(display);impl->queue=std::move(queue);impl->input=std::move(input);
    SetHostPadSource(impl->options.existingPad?impl->options.existingPad:impl->input);
    StartupTrace("host-init-complete");
    std::cerr<<"[ps2-host] gpu="<<impl->display->Device().GpuName()<<" input=SDL3 window=Vulkan\n";
}
bool NativeHost::Alive() {return impl->display && impl->display->Alive();}
bool NativeHost::ParkAtMenu() {return impl->parkAtMenu && impl->parkAtMenu();}
void NativeHost::SetGameStateExtension(GameStateExtension* extension) { impl->gameState=extension; }
void NativeHost::SetScanoutMapper(ScanoutMapper mapper) { impl->display->SetScanoutMapper(mapper); }
void NativeHost::LoadSlot(PS2Runtime& runtime,const StateSlots& slots,unsigned slot) {
    auto saved=slots.ReadProgram(slot,impl->options.statePrograms);
    const auto& io=PS2Runtime::getIoPaths();
    const auto current=io.elfPath.filename().string();
    if (current==saved.name) {
        LoadPausedState(runtime,saved.bytes);
        return;
    }
    if (!std::filesystem::is_regular_file(io.cdRoot/saved.name))
        throw std::runtime_error("The game data is missing the saved disc program");
    // Keep the paused scene until the new executable has accepted the slot.
    // This also covers failures opening files in a moved or incomplete profile.
    impl->previousProgram=Impl::ProgramRestore{{current,SavePausedState(runtime)},slot,{}};
    impl->pendingProgram=Impl::ProgramRestore{std::move(saved),slot,{}};
    runtime.requestStop();
}
std::string NativeHost::PendingStateProgram() const {
    return impl->pendingProgram?impl->pendingProgram->state.name:std::string{};
}
bool NativeHost::RecoverPreviousProgram(std::string error) {
    if (!impl->previousProgram) return false;
    impl->pendingProgram=std::exchange(impl->previousProgram,std::nullopt);
    impl->pendingProgram->error=std::move(error);
    return true;
}
void NativeHost::OnSchedulerReset(PS2Runtime& runtime) {
    if (impl->pauseNewProgram) {
        runtime.eeScheduler().setPaused(true);
        impl->dispatcherReady.store(true,std::memory_order_release);
    }
}
void NativeHost::CapturePausedPicture() {
    impl->WithGraphics([&](GsDevice&) { impl->display->CapturePausedPicture(); });
}
std::vector<uint8_t> NativeHost::SavePausedState(PS2Runtime& runtime) {
    std::vector<uint8_t> state;
    impl->WithGraphics([&](GsDevice&) { state=impl->display->SavePausedPicture(); });
    const auto pictureSize=static_cast<uint32_t>(state.size());
    if (impl->gameState) StateWriter(state).Blob(impl->gameState->Save());
    auto machine=MachineState::Save(runtime, [&](const auto& visit) { impl->WithGraphics(visit); });
    state.reserve(state.size()+machine.size()+4);
    StateWriter(state).Bytes(machine);
    StateWriter(state).Field(pictureSize);
    return state;
}
void NativeHost::LoadPausedState(PS2Runtime& runtime, std::span<const uint8_t> state) {
    if (state.size()<4) throw std::invalid_argument("Incomplete PS2 save state");
    uint32_t pictureSize{};
    StateReader(state.last(4)).Field(pictureSize);
    StateReader parts(state.first(state.size()-4));
    const auto picture=parts.Take(pictureSize);
    auto machine=state.subspan(pictureSize,state.size()-4-pictureSize);
    std::function<void()> installGame;
    if (impl->gameState) {
        const auto extension=parts.Blob();
        installGame=impl->gameState->PrepareLoad(extension);
        machine=machine.subspan(sizeof(uint32_t)+extension.size());
    }
    std::function<void()> install;
    impl->WithGraphics([&](GsDevice&) { install=impl->display->PreparePausedPicture(picture); });
    try {
        MachineState::Load(runtime, [&](const auto& visit) { impl->WithGraphics(visit); },
                           machine);
    } catch (...) {
        impl->WithGraphics([&](GsDevice&) { install={}; });
        throw;
    }
    if (installGame) installGame();
    impl->lastOffered = 0;
    impl->WithGraphics([&](GsDevice&) {
        install(); install={};
        if (impl->afterStateRestore) impl->afterStateRestore();
    });
}
std::unique_ptr<GsCommandBackend> NativeHost::CreateBackend() {
    if(!impl->queue)throw std::logic_error("Initialize PS2 host before creating the producer");
    std::unique_ptr<GsCommandBackend> backend=std::make_unique<SharedQueue>(impl->queue);
    if(!impl->options.capture.empty())backend=std::make_unique<GsRecordingBackend>(
        std::move(backend),impl->options.capture,impl->options.captureBytes,18000);
    return backend;
}
void NativeHost::BeforeInput(uint64_t field,unsigned budgetUs){impl->display->BeforeInput(field,budgetUs);}
void NativeHost::SimulationReady(uint64_t field){impl->display->SimulationReady(field);}
void NativeHost::OfferReadyFrame(PS2Runtime& runtime,uint64_t display2Buffer,unsigned leadUs) {
    const auto& clock=runtime.eeScheduler();
    const auto tick=clock.currentVSyncTick()+1;
    // Both FIFO and early presentation use this same game-side completion.
    SimulationReady(tick);
    if(impl->options.vsync || !impl->options.capture.empty())return;
    const auto deadline=clock.nextVBlankDeadline();
    if(tick==impl->lastOffered || deadline-std::chrono::steady_clock::now()<1ms)return;
    auto frame=runtime.gs().snapshotScanout(tick,unsigned(tick&1));
    frame.dispfb2=display2Buffer;
    frame.presentAfter=deadline-std::chrono::microseconds(leadUs);
    if(impl->queue->TryFrame(frame))impl->lastOffered=tick;
}
void NativeHost::Run(PS2Runtime& runtime,const std::function<void()>& execute,const std::function<void()>& onFrame,
                     const std::function<void(bool)>& setAudioActive) {
    if(!impl->display)throw std::logic_error("PS2 host is not ready");
    auto& display=*impl->display;
    if(impl->queue->GetStats().closed) {
        display.ResetForProgram();
        impl->queue=std::make_shared<GsCommandQueue>(8u*1024u*1024u,2048,display.Device().Completions());
        impl->lastOffered=0;
        SetHostPadSource(impl->options.existingPad?impl->options.existingPad:impl->input);
    }
    auto mailbox=display.Device().Completions();
    mailbox->SetNotifier([&]{runtime.postEeEvent({EeEventType::GsStatus,0,0});});
    runtime.eeScheduler().setGsStatusNotifications(true);
    impl->queue->SetFrameNotifier([&]{runtime.postEeEvent({EeEventType::GsStatus,0,0});});
    std::optional<GsFrame> prepared;
    std::optional<GsFrame> repeat;
    std::optional<uint64_t> previousPage;
    bool presentedRepeat=false;
    uint64_t preparedSerial=0,confirmed=0,held=0,corrected=0,repeated=0;
    const auto* firstVisibleField=impl->options.firstVisibleField;
    bool hasPresented=false, resuming=false;
    impl->afterStateRestore = [&] {
        hasPresented=false;
        prepared.reset();
        repeat.reset();
        previousPage.reset();
        presentedRepeat = false;
    };
    GsDeviceSink sink(display.Device(),[&](const GsFrame& frame){
        if(firstVisibleField && !hasPresented) {
            const auto first=firstVisibleField->load(std::memory_order_acquire);
            if(!first || frame.vsyncTick<first)return;
        }
        const auto present=[&] {
            if(!display.Present(frame))return false;
            if(firstVisibleField && !hasPresented) {
                std::cerr<<"[ps2-host-first-present] field="<<frame.vsyncTick<<'\n';
                if(resuming)StartupTrace("first-resumed-present");
                hasPresented=true;
            }
            return true;
        };
        if(frame.Prepared()) {
            if(prepared || !display.Device().IsReadyPage(frame.dispfb2))return;
            repeat.reset();
            if(!present())return;
            presentedRepeat=false;
            prepared=frame;
            preparedSerial=display.Device().ScanoutRevision(frame.dispfb2);
            return;
        }
        repeat.reset();
        auto result=ReadyResult::Correct;
        if(prepared) {
            result=ConfirmReadyFrame(*prepared,frame,previousPage,
                preparedSerial==display.Device().ScanoutRevision(prepared->dispfb2),
                impl->options.trackFieldBlits && !presentedRepeat);
            if(result==ReadyResult::Confirmed)++confirmed;
            else if(result==ReadyResult::Held) {
                ++held;
                repeat=prepared;
                ++repeat->vsyncTick;repeat->field^=1u;
                repeat->presentAfter+=16667us;
            }
            else ++corrected;
        }
        if(result==ReadyResult::Correct)present();
        previousPage=frame.dispfb2;
        prepared.reset();
        ++impl->frames;if(onFrame)onFrame();
    },[&]{display.WaitPreviousFrame();});
    std::atomic<bool> finished=false;std::exception_ptr executionFailure,ownerFailure;
    display.Device().SetWaitPump([&]{
        if(runtime.isStopRequested() || finished.load(std::memory_order_acquire))throw GsQueueClosed();
        if(!display.Alive())throw GsWindowClosed();
        impl->Poll();
    });
    if(impl->options.waitForBorrowedWindow) {
        impl->parkAtMenu=[&] {
            const auto began=std::chrono::steady_clock::now();
            bool resume=false;
            impl->queue->RunOnConsumer([&] {
                repeat.reset();
                prepared.reset();
                previousPage.reset();
                display.ReleaseBorrowedSurface();
                setAudioActive(false);
                StartupTrace("session-parked");
                if(!impl->options.waitForBorrowedWindow())return;
                StartupTrace("resume-begin");
                display.RestoreBorrowedSurface();
                display.PresentLoadingFrame();
                setAudioActive(true);
                hasPresented=false;
                resuming=true;
                resume=true;
            });
            if(resume)runtime.eeScheduler().RebaseAfterPause(std::chrono::steady_clock::now()-began);
            return resume;
        };
    }
    std::optional<StateMenu> menu;
    if (!impl->options.stateDirectory.empty()) {
        const auto program=PS2Runtime::getIoPaths().elfPath.filename().string();
        menu.emplace(*this,display,runtime,impl->options.stateDirectory,
            impl->options.stateIdentity+"/"+program,impl->options.keyboardConfig,impl->options.gamepadEnabled,
            !impl->options.existingWindow || bool(impl->options.readWindowKeys),
            *(impl->options.existingPad?impl->options.existingPad:impl->input),impl->options.gameId!="rtype-final");
        impl->activeMenu=&*menu;
    }
    struct ClearMenu { Impl& impl; ~ClearMenu(){impl.activeMenu=nullptr;} } clearMenu{*impl};
    auto startupState=std::exchange(impl->pendingProgram,std::nullopt);
    impl->pauseNewProgram=startupState.has_value();
    impl->dispatcherReady=false;
    std::thread producer([&]{
        try {
            std::optional<Vif1DmaWorker> vif1;
            if (impl->options.gameId == "rtype-final") {
                try { vif1.emplace(runtime.memory()); }
                catch (const std::system_error&) { /* Run synchronously on the EE. */ }
            }
            execute();
        } catch (...) { executionFailure=std::current_exception(); }
        finished.store(true,std::memory_order_release);
    });
    try {
        while(!runtime.isStopRequested() && !finished.load(std::memory_order_acquire)) {
            if(!display.Alive())break;
            impl->Poll();
            if(menu) {
                if (startupState && impl->dispatcherReady.exchange(false,std::memory_order_acquire)) {
                    auto& saved=*startupState;
                    menu->RestoreOnEntry(saved.slot,std::move(saved.error),
                        [this,&runtime,bytes=std::move(saved.state.bytes)] {
                            try {
                                LoadPausedState(runtime,bytes);
                                impl->previousProgram.reset();
                            } catch (const std::exception& e) {
                                if (!RecoverPreviousProgram(e.what())) throw;
                                runtime.requestStop();
                            }
                        });
                    startupState.reset();
                }
                if (impl->options.readWindowKeys) {
                    std::array<DeathLabelKeyEvent,128> keys;
                    const auto count=impl->options.readWindowKeys(keys);
                    for (const auto& key:std::span(keys).first(count)) menu->Key(key.code,key.down,key.buttons);
                }
                if (!startupState) menu->Update();
            }
            auto timeout=2ms;
            if(repeat) {
                const auto remaining=repeat->presentAfter-std::chrono::steady_clock::now();
                if(remaining < -4ms || preparedSerial!=display.Device().ScanoutRevision(repeat->dispfb2)) {
                    repeat.reset();
                } else if(remaining<=1ms) {
                    if(display.Present(*repeat,true)) {
                        prepared=repeat;
                        // A repeat can never extend its own lease into another field.
                        presentedRepeat=true;
                        ++repeated;
                    }
                    repeat.reset();
                } else timeout=std::min(timeout,std::chrono::duration_cast<std::chrono::milliseconds>(remaining));
            }
            impl->queue->ConsumeOne(sink,timeout);
        }
    }catch(const GsQueueClosed&) {
    }catch(const GsWindowClosed&) {
        // The owner closes the transport before joining a producer that may
        // be blocked on a full queue, initial upload, frame or SIGNAL.
    }catch(...){ownerFailure=std::current_exception();}
    runtime.requestStop();impl->queue->Close(ownerFailure);producer.join();
    runtime.eeScheduler().setGsStatusNotifications(false);
    impl->parkAtMenu={};
    impl->afterStateRestore={};
    std::cerr<<"[ps2-ready-frame] confirmed="<<confirmed<<" held="<<held<<" repeated="<<repeated<<" corrected="<<corrected<<'\n';
    impl->queue->SetFrameNotifier({});mailbox->SetNotifier({});display.Device().SetWaitPump({});SetHostPadSource({});
    const auto stats=impl->queue->GetStats();
    std::cerr<<"[ps2-host] frames="<<impl->frames<<" readbacks="<<display.Device().ReadbackRequests()
        <<" queue_peak_bytes="<<stats.highWaterBytes<<" queue_peak_commands="<<stats.highWaterCommands<<'\n';
    std::cerr<<"[ps2-host-queue] submitted="<<stats.submitted<<" completed="<<stats.completed<<'\n';
    if(ownerFailure)std::rethrow_exception(ownerFailure);
    if(executionFailure) {
        try{std::rethrow_exception(executionFailure);}
        catch(const GsQueueClosed&){}
        catch(const GsWindowClosed&){}
    }
}
}
