#pragma once
#include "backends/ps2/native_host.h"
#include "backends/ps2/state_archive.h"
#include "death_label_gadget_state.h"
#include "common/death_label_host.h"
#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#include <atomic>
#include <cstring>
#include <iostream>
#include <functional>
#include <stdexcept>
#include <utility>

namespace cave::daioujou_ps2 {

// Return the window once the original Death Label results reach the root
// menu. Explicit EXIT still uses the original LoadExecPS2 request.
class DeathLabelSession final : public ps2::GameStateExtension {
public:
    using ObserveFrame = std::function<void(const uint8_t*,bool,bool)>;

    explicit DeathLabelSession(PS2Runtime& runtime, const DeathLabelActions* actions = nullptr,
                               ObserveFrame observe = {}, std::atomic_uint64_t* firstVisibleField = nullptr,
                               DeathLabelGadgetFeed* feed = nullptr)
        : runtime_(runtime), original_(runtime.lookupFunction(FrameEntry)),
          initOptions_(runtime.lookupFunction(InitOptionsEntry)), actions_(actions), observe_(std::move(observe)),
          firstVisibleField_(firstVisibleField), feed_(feed), awaitingSelect_(firstVisibleField != nullptr) {
        applyMonitor_ = runtime.lookupFunction(ApplyMonitorEntry);
        if (active_ || !original_ || !initOptions_ || !applyMonitor_ || !runtime_.replaceFunction(FrameEntry, &Frame))
            throw std::runtime_error("Cannot start hosted Death Label");
        if (!runtime_.replaceFunction(InitOptionsEntry, &InitOptions)) {
            runtime_.replaceFunction(FrameEntry, original_);
            throw std::runtime_error("Cannot set hosted Death Label defaults");
        }
        if (actions_) {
            consumeInput_ = runtime_.lookupFunction(ConsumeInputEntry);
            if (!consumeInput_ || !runtime_.replaceFunction(ConsumeInputEntry, &ConsumeInput)) {
                runtime_.replaceFunction(InitOptionsEntry, initOptions_);
                runtime_.replaceFunction(FrameEntry, original_);
                throw std::runtime_error("Cannot bind hosted Death Label controls");
            }
            rootMenu_ = runtime_.lookupFunction(RootMenuEntry);
            if (!rootMenu_ || !runtime_.replaceFunction(RootMenuEntry, &StartFromRootMenu)) {
                runtime_.replaceFunction(ConsumeInputEntry, consumeInput_);
                runtime_.replaceFunction(InitOptionsEntry, initOptions_);
                runtime_.replaceFunction(FrameEntry, original_);
                throw std::runtime_error("Cannot bind hosted Death Label entry");
            }
        }
        if (!runtime_.replaceFunction(ApplyMonitorEntry, &ApplyHostedMonitor)) {
            if (rootMenu_) runtime_.replaceFunction(RootMenuEntry, rootMenu_);
            if (consumeInput_) runtime_.replaceFunction(ConsumeInputEntry, consumeInput_);
            runtime_.replaceFunction(InitOptionsEntry, initOptions_);
            runtime_.replaceFunction(FrameEntry, original_);
            throw std::runtime_error("Cannot bind hosted Death Label display");
        }
        if (firstVisibleField_) {
            const auto sound = runtime_.lookupFunction(MenuConfirmSoundEntry);
            if (sound && runtime_.replaceFunction(MenuConfirmSoundEntry, &PlayConfirmSound))
                confirmSound_ = sound;
        }
        active_ = this;
        runtime_.nativeHost().SetGameStateExtension(this);
    }
    ~DeathLabelSession() {
        runtime_.nativeHost().SetGameStateExtension(nullptr);
        runtime_.replaceFunction(ApplyMonitorEntry, applyMonitor_);
        if (confirmSound_) runtime_.replaceFunction(MenuConfirmSoundEntry, confirmSound_);
        if (rootMenu_) runtime_.replaceFunction(RootMenuEntry, rootMenu_);
        if (consumeInput_) runtime_.replaceFunction(ConsumeInputEntry, consumeInput_);
        runtime_.replaceFunction(InitOptionsEntry, initOptions_);
        runtime_.replaceFunction(FrameEntry, original_);
        active_ = nullptr;
    }
    DeathLabelSession(const DeathLabelSession&) = delete;
    DeathLabelSession& operator=(const DeathLabelSession&) = delete;

    bool Completed() const { return completed_; }

    std::vector<uint8_t> Save() const override {
        std::vector<uint8_t> bytes;
        ps2::StateWriter out(bytes);
        out.Fields(uint32_t{1},played_,directStart_,completed_,awaitingSelect_,entryTick_,
                   firstVisibleField_?firstVisibleField_->load(std::memory_order_acquire):uint64_t{0});
        auto history=feed_?feed_->History():DeathLabelGadgetHistory{};
        history.ArchiveFields(out);
        return bytes;
    }
    std::function<void()> PrepareLoad(std::span<const uint8_t> bytes) override {
        ps2::StateReader in(bytes);
        uint32_t version{};
        bool played{},direct{},completed{},awaiting{};
        uint64_t entry{},visible{};
        in.Fields(version,played,direct,completed,awaiting,entry,visible);
        if (version!=1 || (awaiting && (!firstVisibleField_ || visible)))
            throw std::invalid_argument("Incompatible Death Label session state");
        DeathLabelGadgetHistory history;
        history.ArchiveFields(in);
        in.Finish();
        return [this,played,direct,completed,awaiting,entry,visible,history] {
            played_=played;
            directStart_=direct;
            completed_=completed;
            awaitingSelect_=awaiting;
            entryTick_=entry;
            // Older states can restore a YOKO display circuit alongside the
            // hosted TATE drawing mode. Let the game program both together.
            runtime_.memory().getRDRAM()[DisplayModeChanged] = 1;
            if (firstVisibleField_) firstVisibleField_->store(visible,std::memory_order_release);
            if (feed_) feed_->RestoreHistory(history);
        };
    }

private:
    // SLPS-25233 DEATH.ELF. The regular frame loop calls this entry after
    // processing the previous field; its earlier startup calls use a
    // different return address. Menu state 1 / page 0 is the root menu.
    static constexpr uint32_t FrameEntry = 0x1afd60, FrameReturn = 0x1e65e8;
    static constexpr uint32_t BootFrameReturn = 0x1e64dc;
    static constexpr uint32_t GuestGp = 0x2965f0;
    static constexpr uint32_t Playing = GuestGp - 0x5cb0;
    static constexpr uint32_t Scene = GuestGp - 0x54a8;
    static constexpr uint8_t FighterSelectScene = 19;
    static constexpr uint64_t StartupFieldLimit = 60 * 60;
    static constexpr uint32_t Menu = GuestGp - 0x59b0;
    static constexpr uint32_t MenuPage = GuestGp - 0x5920;
    static constexpr uint32_t InitOptionsEntry = 0x238160, MapDisplay = GuestGp - 0x5d88;
    static constexpr uint32_t ApplyMonitorEntry = 0x1b5c50, EffectiveMonitorMode = GuestGp - 0x6530;
    static constexpr uint32_t DisplayModeChanged = GuestGp - 0x5a88;
    static constexpr uint32_t MonitorFlip = GuestGp - 0x5d20, TateModeTable = GuestGp - 0x6558;
    static constexpr uint32_t ConsumeInputEntry = 0x16b450, ConsumeInputReturn = 0x1afd98;
    static constexpr uint32_t PlayerOnePad = 0x61ad3c, ArcadeInput = 0x290818;
    static constexpr uint32_t RootMenuEntry = 0x1b57d0, RootMenuReturn = 0x1b570c;
    static constexpr uint32_t MenuCursor = GuestGp - 0x5950;
    static constexpr uint32_t MenuConfirmSoundEntry = 0x18e490, RootConfirmSoundReturn = 0x1b5870;
    static constexpr uint32_t PlayerOneMenuButtons = 0x61acf0, MenuConfirmEdge = 0x61acf8;

    static void StartFromRootMenu(uint8_t* memory, R5900Context* ctx, PS2Runtime* runtime) {
        auto& session = *active_;
        if (!session.directStart_ && getRegU32(ctx,31) == RootMenuReturn &&
            getRegU32(ctx,28) == GuestGp && memory[Menu] == 1 && memory[MenuPage] == 0) {
            // Start through the original confirmation path. This initializes
            // the stage and fighter-select screens with the loaded options.
            memory[MenuCursor] = 1;
            constexpr uint8_t confirm = 0x20;
            const auto held = std::exchange(memory[PlayerOneMenuButtons], confirm);
            const auto pressed = std::exchange(memory[MenuConfirmEdge], confirm);
            session.rootMenu_(memory,ctx,runtime);
            memory[MenuConfirmEdge] = pressed;
            memory[PlayerOneMenuButtons] = held;
            session.directStart_ = memory[Menu] == 4;
            return;
        }
        session.rootMenu_(memory,ctx,runtime);
    }

    static void PlayConfirmSound(uint8_t* memory, R5900Context* ctx, PS2Runtime* runtime) {
        const auto& session = *active_;
        const auto caller = getRegU32(ctx,31);
        if (session.awaitingSelect_ && !session.directStart_ && caller == RootConfirmSoundReturn &&
            getRegU32(ctx,28) == GuestGp && memory[Menu] == 1 && memory[MenuPage] == 0 &&
            memory[MenuCursor] == 1) {
            // The hosted entry confirms Game Start behind the loading screen.
            ctx->pc = caller;
            return;
        }
        session.confirmSound_(memory,ctx,runtime);
    }

    static void InitOptions(uint8_t* memory, R5900Context* ctx, PS2Runtime* runtime) {
        active_->initOptions_(memory,ctx,runtime);
        // The original option remains editable in the pause menu and saved
        // settings are still applied by the memory-card loader.
        memory[MapDisplay] = 0;
    }

    static void ApplyHostedMonitor(uint8_t* memory, R5900Context* ctx, PS2Runtime* runtime) {
        active_->applyMonitor_(memory,ctx,runtime);
        // Native TATE supplies the sharp arcade image before the game's YOKO
        // resampling. The compositor turns it into the PS4 orientation. Only
        // the applied drawing mode changes, leaving the player's card intact.
        const int32_t tate = static_cast<int8_t>(memory[TateModeTable]);
        std::memcpy(memory + EffectiveMonitorMode, &tate, sizeof tate);
        memory[MonitorFlip] = 0;
    }

    static void ConsumeInput(uint8_t* memory, R5900Context* ctx, PS2Runtime* runtime) {
        const auto& session = *active_;
        if (getRegU32(ctx,31) == ConsumeInputReturn && getRegU32(ctx,28) == GuestGp &&
            memory[Playing] && !memory[Menu]) {
            // The pad reader has already sampled the host once this frame.
            // DEATH.ELF stores its raw pad bytes in packet order and feeds
            // active-low A/B/C to the arcade game through this input byte.
            const unsigned buttons = (unsigned(memory[PlayerOnePad]) << 8) | memory[PlayerOnePad + 1];
            const auto& actions = *session.actions_;
            unsigned mapped = memory[ArcadeInput] | 0xe0;
            if (buttons & actions.shot) mapped &= ~0x20u;
            if (buttons & actions.bomb) mapped &= ~0x40u;
            if (buttons & actions.rapid) mapped &= ~0x80u;
            memory[ArcadeInput] = static_cast<std::uint8_t>(mapped);
        }
        session.consumeInput_(memory,ctx,runtime);
    }

    void ShortenStartupPresentation(uint8_t* memory, uint32_t caller) const {
        constexpr uint32_t LogoState = GuestGp - 0x5840, LogoOpacity = GuestGp - 0x5848;
        if (caller == BootFrameReturn) {
            // State 3 is the logo fade after the disc loader has finished.
            if (memory[LogoState] == 3) {
                constexpr uint16_t lastFadeStep = 8;
                std::memcpy(memory + LogoOpacity, &lastFadeStep, sizeof lastFadeStep);
            }
            return;
        }

        const auto readWord = [memory](uint32_t address) {
            uint32_t value;
            std::memcpy(&value, memory + address, sizeof value);
            return value;
        };
        const auto writeWord = [memory](uint32_t address, uint32_t value) {
            std::memcpy(memory + address, &value, sizeof value);
        };
        constexpr uint32_t CardOperation = GuestGp - 0x5ab8, CardDialog = GuestGp - 0x5ac0;
        constexpr uint32_t CardMode = GuestGp - 0x5adc, CardStep = GuestGp - 0x5ae8;
        constexpr uint32_t CardCheckHold = GuestGp - 0x5af4, CardLoadHold = GuestGp - 0x5ae0;
        constexpr uint32_t CardLoadResultStep = GuestGp - 0x5ac4;
        constexpr uint32_t CardFinishing = GuestGp - 0x5ad0, CardOpacity = GuestGp - 0x5ac8;
        if (readWord(CardDialog) == 1) {
            const auto operation = readWord(CardOperation);
            const auto mode = memory[CardMode], step = memory[CardStep];
            // Keep the original GetInfo, open, read and completion checks.
            // These counters only hold the checking and result messages on screen.
            if (operation == 3 && mode == 50 && step == 1)
                memory[CardCheckHold] = 1;
            if (operation == 4 && mode == 21) {
                // The first wait tests zero before decrementing. The result
                // wait decrements first and advances when it reaches zero.
                if (step == 1) memory[CardLoadHold] = 0;
                if (step == 66) memory[CardLoadHold] = 1;
            }
            if (operation == 4 && mode == 23) {
                const auto resultStep = readWord(CardLoadResultStep);
                if (resultStep == 1 || resultStep == 7) memory[CardCheckHold] = 1;
            }
            if ((operation == 3 || operation == 4) && readWord(CardFinishing) == 1)
                writeWord(CardOpacity, 0);
        }

        constexpr uint32_t RootMenuPhase = GuestGp - 0x5928;
        constexpr uint32_t MenuFade = GuestGp - 0x595c, MenuOpacity = GuestGp - 0x58ec;
        if (memory[Menu] == 1 && memory[MenuPage] == 0 && memory[RootMenuPhase] == 1) {
            // Group zero has six opening slides. The guest snaps each item to
            // its actual destination on expiry before enabling root confirmation.
            constexpr uint32_t FirstSlideTimer = 0x620190 + 0x28, SlideStride = 0x38;
            for (unsigned i = 0; i < 6; ++i) writeWord(FirstSlideTimer + i * SlideStride, 0);
            if (memory[MenuFade] == 1) writeWord(MenuOpacity, 124);
        }

        constexpr uint32_t ScreenFade = GuestGp - 0x5a8c, ScreenOpacity = GuestGp - 0x5a98;
        constexpr uint32_t ScreenFadeStep = GuestGp - 0x5a94;
        if (directStart_ && memory[Menu] == 4 && memory[ScreenFade] == 3) {
            int16_t step;
            std::memcpy(&step, memory + ScreenFadeStep, sizeof step);
            // Finish the fade to black before the original mode switch.
            if (step == 8) {
                constexpr uint16_t opaque = 128;
                std::memcpy(memory + ScreenOpacity, &opaque, sizeof opaque);
            }
        }
    }

    bool RestartAtMenu(PS2Runtime& runtime, uint64_t tick) {
        if (!firstVisibleField_) return false;
        firstVisibleField_->store(0,std::memory_order_release);
        if (!runtime.nativeHost().ParkAtMenu()) return false;
        played_ = directStart_ = false;
        awaitingSelect_ = true;
        entryTick_ = tick;
        return true;
    }

    static void Frame(uint8_t* memory, R5900Context* ctx, PS2Runtime* runtime) {
        auto& session = *active_;
        const auto caller = getRegU32(ctx,28) == GuestGp ? getRegU32(ctx,31) : 0;
        if (session.awaitingSelect_ && (caller == BootFrameReturn || caller == FrameReturn))
            session.ShortenStartupPresentation(memory, caller);
        if (caller == FrameReturn) {
            const bool playing = memory[Playing] != 0;
            const auto menu = memory[Menu];
            const auto tick=runtime->eeScheduler().currentVSyncTick();
            if (session.awaitingSelect_) {
                // The scene switches once the root menu has faded out. Let
                // the selection draw reach the GS display page before showing it.
                if (session.directStart_ && menu == 0 && memory[Scene] == FighterSelectScene) {
                    // With no saved options the retail menu skips applying a
                    // monitor change and leaves its startup GS layout active.
                    memory[DisplayModeChanged] = 1;
                    session.firstVisibleField_->store(tick+2,std::memory_order_release);
                    session.awaitingSelect_ = false;
                    std::cerr<<"[ps2-death-label-entry] fighter_select_field="<<tick+2<<'\n';
                } else if (tick - session.entryTick_ >= StartupFieldLimit) {
                    // The player cannot act on a startup screen that the host hides.
                    std::cerr<<"[ps2-death-label-entry] fighter selection did not open\n";
                    runtime->requestStop();
                    return;
                }
            }
            if (session.observe_) session.observe_(memory,playing,menu != 0);
            session.played_ |= playing && menu == 0;
            if ((session.played_ || session.directStart_) && !playing && menu == 1 && memory[MenuPage] == 0) {
                if (!session.played_ || !session.RestartAtMenu(*runtime,tick)) {
                    session.completed_ = true;
                    runtime->requestStop();
                    return;
                }
            }
        }
        session.original_(memory,ctx,runtime);
    }

    static inline DeathLabelSession* active_{};
    PS2Runtime& runtime_;
    PS2Runtime::RecompiledFunction original_;
    PS2Runtime::RecompiledFunction initOptions_;
    PS2Runtime::RecompiledFunction applyMonitor_{};
    const DeathLabelActions* actions_{};
    PS2Runtime::RecompiledFunction consumeInput_{};
    PS2Runtime::RecompiledFunction rootMenu_{};
    PS2Runtime::RecompiledFunction confirmSound_{};
    ObserveFrame observe_;
    std::atomic_uint64_t* firstVisibleField_{};
    DeathLabelGadgetFeed* feed_{};
    bool played_{}, directStart_{}, completed_{};
    bool awaitingSelect_{};
    uint64_t entryTick_{};
};

}
