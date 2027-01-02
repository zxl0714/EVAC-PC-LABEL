#include "configured_input.h"
#include "guide.h"
#include "common/solo_input.h"
#include <atomic>
#include <thread>
#include "input_state.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <rex/input/input_driver.h>
#include <rex/input/input_system.h>
#include <rex/input/guest_input_frame.h>
#include <rex/input/sdl/sdl_input_driver.h>
#include <rex/logging.h>
#include <rex/cvar.h>
#include <rex/ui/virtual_key.h>

REXCVAR_DEFINE_BOOL(input_diagnostics,false,"Input","Bounded keyboard event and guest poll diagnostics");

namespace cave::xbox360 {
namespace {
using namespace rex;
using namespace rex::input;

uint64_t InputTraceClock() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Measure the guest's input sampling cadence independently of host presentation.
// Never record the player's keys. Report only irregular windows, once per two seconds.
struct PollTiming {
    uint64_t start{},last{},maxGap{},maxRead{},missed{},frame{},gapEnd{};
    void Sample(unsigned user,uint64_t readStart) {
        const auto now=InputTraceClock();
        const auto current=GuestInputFrame();
        if(!last || now-last>2000000 || current<frame) {
            *this={now,now,0,0,0,current};
            return;
        }
        if(now-last>maxGap) {maxGap=now-last;gapEnd=now;}
        maxRead=std::max(maxRead,now-readStart);
        if(current>frame+1)missed+=current-frame-1;
        last=now;
        frame=current;
        if(now-start<2000000)return;
        if(maxGap>25000 || maxRead>3000 || missed)
            REXLOG_INFO("INPUT_TIMING slot={} frame={} max_gap_us={} max_poll_us={} skipped_vblanks={} gap_end_us={}",
                        user,frame,maxGap,maxRead,missed,gapEnd);
        start=now;
        maxGap=maxRead=missed=0;
    }
};

void ObservePoll(uint32_t user,uint64_t begin) {
    // Futari's main and gameplay threads both sample the same slot. A regular
    // main-thread poll must not hide a gap on the thread updating the ship.
    thread_local std::array<PollTiming,4> timing{};
    if(user<timing.size())timing[user].Sample(user,begin);
}

class KeyboardDriver final : public InputDriver, public ui::WindowInputListener, public ui::WindowListener {
public:
    KeyboardDriver(const Settings& settings,uint32_t slot) : InputDriver(nullptr,127), slot_(slot),
        state_(settings,slot==1), trace_(REXCVAR_GET(input_diagnostics)), keyboard_only_(!settings.gamepad_enabled) {
        for (const auto& binding:settings.KeyboardRightStick(slot==1)) right_stick_enabled_|=!binding.keys.empty();
    }
    ~KeyboardDriver() override { Detach(); }
    X_STATUS Setup() override { return X_STATUS_SUCCESS; }
    bool IsKeyboardEmulation() const override { return true; }
    void OnWindowAvailable(ui::Window* target) override {
        Detach();
        target_=target;
        if (target_) {
            // Receive releases before overlays consume them. Downs are gated
            // by is_active(), so typing in a dialog never controls the game.
            target_->AddInputListener(this,127);
            target_->AddListener(this);
            std::lock_guard lock(mutex_);
            state_.SetFocus(target_->HasFocus());
            if (trace_) REXLOG_INFO("INPUT_DIAG attached focus={}",target_->HasFocus());
        }
    }
    X_RESULT GetCapabilities(uint32_t user, uint32_t, X_INPUT_CAPABILITIES* caps) override {
        if (user!=slot_) return X_ERROR_DEVICE_NOT_CONNECTED;
        if (!caps) return X_ERROR_BAD_ARGUMENTS;
        *caps={}; caps->type=1; caps->sub_type=1;
        caps->gamepad.buttons=0xF3FF;
        caps->gamepad.left_trigger=caps->gamepad.right_trigger=255;
        if (right_stick_enabled_) caps->gamepad.thumb_rx=caps->gamepad.thumb_ry=32767;
        return X_ERROR_SUCCESS;
    }
    X_RESULT GetState(uint32_t user, X_INPUT_STATE* output) override {
        if (user!=slot_) return X_ERROR_DEVICE_NOT_CONNECTED;
        if (!output) return X_ERROR_BAD_ARGUMENTS;
        const auto begin=keyboard_only_?InputTraceClock():0;
        const auto active=is_active();
        std::lock_guard lock(mutex_);
        if (!active) {state_.ClearKeys();events_.clear();}
        const auto snapshot=state_.PollFrame(rex::input::GuestInputFrame(),active);
        ++polls_;
        if (trace_ && trace_remaining_ && (snapshot!=last_ || (polls_ & (polls_-1))==0)) {
            --trace_remaining_;
            REXLOG_INFO("INPUT_DIAG poll count={} active={} buttons={:04X} t_us={} frame={} lt={} rt={} rx={} ry={}",
                polls_,active,snapshot.buttons,InputTraceClock(),rex::input::GuestInputFrame(),
                snapshot.left_trigger,snapshot.right_trigger,snapshot.thumb_rx,snapshot.thumb_ry);
        }
        if (snapshot!=last_) {last_=snapshot; ++packet_;}
        *output={}; output->packet_number=packet_; output->gamepad.buttons=snapshot.buttons;
        output->gamepad.left_trigger=snapshot.left_trigger;
        output->gamepad.right_trigger=snapshot.right_trigger;
        output->gamepad.thumb_rx=snapshot.thumb_rx;
        output->gamepad.thumb_ry=snapshot.thumb_ry;
        if(keyboard_only_)ObservePoll(user,begin);
        return X_ERROR_SUCCESS;
    }
    X_RESULT SetState(uint32_t user,X_INPUT_VIBRATION*) override {
        return user==slot_ ? X_ERROR_SUCCESS : X_ERROR_DEVICE_NOT_CONNECTED;
    }
    X_RESULT GetKeystroke(uint32_t user,uint32_t,X_INPUT_KEYSTROKE* output) override {
        if (user!=slot_ && user!=0xFF) return X_ERROR_DEVICE_NOT_CONNECTED;
        if (!output) return X_ERROR_BAD_ARGUMENTS;
        const auto active=is_active();
        std::lock_guard lock(mutex_);
        if (!active) {state_.ClearKeys();events_.clear();}
        if (events_.empty()) return X_ERROR_EMPTY;
        *output=events_.front(); events_.pop_front();
        return X_ERROR_SUCCESS;
    }
    void OnKeyDown(ui::KeyEvent& event) override {
        const bool active=is_active();
        if (!event.is_handled() && active) Key(static_cast<uint16_t>(event.virtual_key()),true,event.prev_state());
        else if (trace_) {
            std::lock_guard lock(mutex_);
            if (trace_remaining_) {--trace_remaining_; REXLOG_INFO("INPUT_DIAG ignored key={} active={} handled={}",static_cast<uint16_t>(event.virtual_key()),active,event.is_handled());}
        }
    }
    void OnKeyUp(ui::KeyEvent& event) override { Key(static_cast<uint16_t>(event.virtual_key()),false); }
    void OnGotFocus(ui::UISetupEvent&) override { std::lock_guard lock(mutex_); state_.SetFocus(true); }
    void OnLostFocus(ui::UISetupEvent&) override { std::lock_guard lock(mutex_); state_.SetFocus(false); events_.clear(); }
    void OnClosing(ui::UIEvent&) override { Detach(); }
private:
    void Detach() {
        if (!target_) return;
        target_->RemoveInputListener(this); target_->RemoveListener(this); target_=nullptr;
        std::lock_guard lock(mutex_); state_.SetFocus(false); events_.clear();
    }
    void Key(uint16_t key,bool down,bool repeat=false) {
        std::lock_guard lock(mutex_);
        const auto before=state_.Snapshot();
        state_.SetKey(key,down);
        const auto after=state_.Snapshot();
        if (trace_ && trace_remaining_) {
            --trace_remaining_;
            REXLOG_INFO("INPUT_DIAG key={} down={} repeat={} before={:04X} after={:04X} polls={} t_us={} frame={}",
                key,down,repeat,before.buttons,after.buttons,polls_,InputTraceClock(),rex::input::GuestInputFrame());
        }
        const auto oldBits=uint32_t(before.buttons)|(before.left_trigger?0x10000:0)|(before.right_trigger?0x20000:0);
        const auto newBits=uint32_t(after.buttons)|(after.left_trigger?0x10000:0)|(after.right_trigger?0x20000:0);
        const auto source=state_.Snapshot(true,key);
        const auto repeats=repeat ? uint32_t(source.buttons)|(source.left_trigger?0x10000:0)|(source.right_trigger?0x20000:0) : 0;
        constexpr std::array<std::pair<uint32_t,ui::VirtualKey>,16> keys{{
            {1,ui::VirtualKey::kXInputPadDpadUp},{2,ui::VirtualKey::kXInputPadDpadDown},
            {4,ui::VirtualKey::kXInputPadDpadLeft},{8,ui::VirtualKey::kXInputPadDpadRight},
            {0x10,ui::VirtualKey::kXInputPadStart},{0x20,ui::VirtualKey::kXInputPadBack},
            {0x40,ui::VirtualKey::kXInputPadLThumbPress},{0x80,ui::VirtualKey::kXInputPadRThumbPress},
            {0x100,ui::VirtualKey::kXInputPadLShoulder},{0x200,ui::VirtualKey::kXInputPadRShoulder},
            {0x1000,ui::VirtualKey::kXInputPadA},{0x2000,ui::VirtualKey::kXInputPadB},
            {0x4000,ui::VirtualKey::kXInputPadX},{0x8000,ui::VirtualKey::kXInputPadY},
            {0x10000,ui::VirtualKey::kXInputPadLTrigger},{0x20000,ui::VirtualKey::kXInputPadRTrigger}}};
        for (const auto& [bit,padKey] : keys) if (((oldBits^newBits)|repeats)&bit) {
            X_INPUT_KEYSTROKE stroke{};
            stroke.user_index=static_cast<uint8_t>(slot_);
            stroke.virtual_key=static_cast<uint16_t>(padKey);
            stroke.flags=(newBits&bit)?X_INPUT_KEYSTROKE_KEYDOWN:X_INPUT_KEYSTROKE_KEYUP;
            if (!((oldBits^newBits)&bit) && (repeats&bit)) stroke.flags=X_INPUT_KEYSTROKE_KEYDOWN|X_INPUT_KEYSTROKE_REPEAT;
            if (events_.size()==64) events_.pop_front();
            events_.push_back(stroke);
        }
    }
    ui::Window* target_{};
    std::mutex mutex_;
    const uint32_t slot_;
    KeyboardState state_;
    KeyboardSnapshot last_{};
    uint32_t packet_{};
    std::deque<X_INPUT_KEYSTROKE> events_;
    bool trace_{};
    const bool keyboard_only_;
    bool right_stick_enabled_{};
    uint32_t trace_remaining_{256};
    uint64_t polls_{};
};

class GamepadDriver final : public InputDriver {
public:
    explicit GamepadDriver(const Settings& settings) : InputDriver(nullptr,10), inner_(nullptr,10),
        deadzone_(settings.deadzone),solo_(settings.solo_auto),shift_(ShiftMask(settings.stick_shift,true)) {}
    X_STATUS Setup() override { return inner_.Setup(); }
    void OnWindowAvailable(ui::Window* window) override {
        inner_.set_is_active_callback([this]{return is_active();});
        inner_.OnWindowAvailable(window);
    }
    X_RESULT GetCapabilities(uint32_t user,uint32_t flags,X_INPUT_CAPABILITIES* caps) override {
        if(!solo_)return inner_.GetCapabilities(user,flags,caps);
        if(user)return X_ERROR_DEVICE_NOT_CONNECTED;
        auto slot=selected_.load();
        auto result=inner_.GetCapabilities(slot,flags,caps);
        return result==X_ERROR_SUCCESS?result:inner_.GetCapabilities(1-slot,flags,caps);
    }
    X_RESULT GetState(uint32_t user,X_INPUT_STATE* state) override {
        const auto begin=InputTraceClock();
        if(solo_ && user)return X_ERROR_DEVICE_NOT_CONNECTED;
        if(!state)return X_ERROR_BAD_ARGUMENTS;
        std::lock_guard guard(poll_lock_);
        auto result=X_RESULT(X_ERROR_DEVICE_NOT_CONNECTED);
        if(solo_) {
            X_INPUT_STATE ports[2]{};
            X_RESULT status[2]{};
            for(unsigned i=0;i<2;++i) {
                status[i]=inner_.GetState(i,&ports[i]);
                const auto& g=ports[i].gamepad;
                route_.Sample(i,status[i]==X_ERROR_SUCCESS,g.buttons,g.thumb_lx,g.thumb_ly,
                              g.thumb_rx,g.thumb_ry,g.left_trigger,g.right_trigger);
            }
            if(status[route_.primary]!=X_ERROR_SUCCESS)route_.primary=1-route_.primary;
            selected_=route_.primary;
            result=status[route_.primary];
            *state=ports[route_.primary];
        } else result=inner_.GetState(user,state);
        ObservePoll(user,begin);
        if (result==X_ERROR_SUCCESS && state) {
            auto [lx,ly]=ApplyDeadzone(state->gamepad.thumb_lx,state->gamepad.thumb_ly,deadzone_);
            auto [rx,ry]=ApplyDeadzone(state->gamepad.thumb_rx,state->gamepad.thumb_ry,deadzone_);
            unsigned buttons=state->gamepad.buttons;
            const unsigned port=solo_?selected_.load():user;
            if(port<guide_down_.size()) {
                bool down=(buttons&X_INPUT_GAMEPAD_GUIDE)!=0;
                if(down && !guide_down_[port].exchange(true) && !Guide::Active())OpenGuide(port);
                if(!down)guide_down_[port]=false;
            }
            buttons&=~X_INPUT_GAMEPAD_GUIDE;
            if(buttons&shift_) {
                ShiftDirections<int16_t>(buttons,true,0,-32768,32767,lx,ly,rx,ry);
                buttons&=~(shift_|15u);
            }
            state->gamepad.buttons=uint16_t(buttons);
            state->gamepad.thumb_lx=lx; state->gamepad.thumb_ly=ly;
            state->gamepad.thumb_rx=rx; state->gamepad.thumb_ry=ry;
        }
        return result;
    }
    X_RESULT SetState(uint32_t user,X_INPUT_VIBRATION* vibration) override {
        if(solo_ && user)return X_ERROR_DEVICE_NOT_CONNECTED;
        return inner_.SetState(solo_?selected_.load():user,vibration);
    }
    X_RESULT GetKeystroke(uint32_t user,uint32_t flags,X_INPUT_KEYSTROKE* stroke) override {
        if(solo_ && user!=0 && user!=0xff)return X_ERROR_DEVICE_NOT_CONNECTED;
        auto result=inner_.GetKeystroke(solo_?selected_.load():user,flags,stroke);
        if(solo_ && result==X_ERROR_SUCCESS && stroke)stroke->user_index=0;
        return result;
    }
private:
    sdl::SDLInputDriver inner_;
    double deadzone_;
    bool solo_;
    unsigned shift_;
    std::mutex poll_lock_;
    SoloInput route_;
    std::atomic<unsigned> selected_{};
    std::array<std::atomic_bool,4> guide_down_{};
    std::jthread monitor_;
    void OpenGuide(unsigned port) {
        // Some titles stop polling XInput during XN_SYS_UI. Read the release
        // and second press independently, only while the Guide is active.
        if(monitor_.joinable()){monitor_.request_stop();monitor_.join();}
        if(!Guide::Change(Guide::Action::Open))return;
        monitor_=std::jthread([this,port](std::stop_token stop) {
            bool released=false;
            while(!stop.stop_requested() && Guide::Active()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                if(stop.stop_requested() || !Guide::Active())break;
                X_INPUT_STATE pad{};
                const bool lost=inner_.GetState(port,&pad)!=X_ERROR_SUCCESS;
                const bool pressed=(pad.gamepad.buttons&X_INPUT_GAMEPAD_GUIDE)!=0;
                if(lost || (released && pressed)) {
                    guide_down_[port]=pressed;
                    Guide::Change(Guide::Action::Close);
                    break;
                }
                if(!pressed)released=true;
            }
        });
    }
};
}
std::unique_ptr<rex::system::IInputSystem> CreateConfiguredInput(const Settings& settings,bool tool_mode) {
    if (tool_mode) throw std::runtime_error("Configured player input must not initialize in tool mode");
    auto input=std::make_unique<rex::input::InputSystem>(nullptr);
    if (settings.gamepad_enabled) {
        auto pad=std::make_unique<GamepadDriver>(settings);
        if (pad->Setup()!=X_STATUS_SUCCESS) throw std::runtime_error("SDL gamepad setup failed");
        input->AddDriver(std::move(pad));
        if(settings.swap_players && !settings.solo_auto)input->SelectPrimaryController(1);
    }
    const unsigned players=!settings.solo_auto && settings.HasSecondKeyboardPlayer()?2:1;
    for(unsigned slot=0;slot<players;++slot) {
        auto keyboard=std::make_unique<KeyboardDriver>(settings,slot);
        keyboard->Setup(); input->AddDriver(std::move(keyboard));
    }
    REXLOG_INFO("Input: keyboard players={} SDL gamepad={} deadzone={}",players,settings.gamepad_enabled,settings.deadzone);
    return input;
}
}
