#include "input/input_state.h"
#include "input/configured_input.h"
#include <cmath>
#include <array>
#include <iostream>
#include <stdexcept>
#include <rex/input/input.h>
#include <rex/input/guest_input_frame.h>
#include <rex/input/input_system.h>
#include <rex/input/input_driver.h>
#include <rex/ui/keybinds.h>
using namespace cave::xbox360;
using cave::KeyCode;
using rex::X_RESULT;
auto ParseSettings(std::string_view text) { return cave::ParseSettings(text,"espgaluda2"); }
void Require(bool condition,const char* reason) {if (!condition) throw std::runtime_error(reason);}
class KeystrokeDriver final : public rex::input::InputDriver {
public:
    explicit KeystrokeDriver(bool empty):InputDriver(nullptr,0),empty_(empty){}
    rex::X_STATUS Setup() override {return 0;}
    rex::X_RESULT GetCapabilities(uint32_t,uint32_t,rex::input::X_INPUT_CAPABILITIES*) override {return 0;}
    rex::X_RESULT GetState(uint32_t,rex::input::X_INPUT_STATE*) override {return 0;}
    rex::X_RESULT SetState(uint32_t,rex::input::X_INPUT_VIBRATION*) override {return 0;}
    rex::X_RESULT GetKeystroke(uint32_t,uint32_t,rex::input::X_INPUT_KEYSTROKE* output) override {
        if(empty_)return X_ERROR_EMPTY;
        *output={}; output->virtual_key=0x5800; return 0;
    }
private:bool empty_;
};
class StateDriver final : public rex::input::InputDriver {
public:
    explicit StateDriver(bool keyboard):InputDriver(nullptr,0),keyboard_(keyboard) {connected[0]=true;}
    rex::X_STATUS Setup() override {return 0;}
    bool IsKeyboardEmulation() const override {return keyboard_;}
    rex::X_RESULT GetCapabilities(uint32_t user,uint32_t,rex::input::X_INPUT_CAPABILITIES* output) override {
        if(user>=connected.size() || !connected[user]) return X_ERROR_DEVICE_NOT_CONNECTED;
        *output={};output->sub_type=static_cast<uint8_t>(user+1);return 0;
    }
    rex::X_RESULT GetState(uint32_t user,rex::input::X_INPUT_STATE* output) override {
        if(user>=connected.size() || !connected[user]) return X_ERROR_DEVICE_NOT_CONNECTED;
        *output=states[user];return 0;
    }
    rex::X_RESULT SetState(uint32_t user,rex::input::X_INPUT_VIBRATION*) override {
        if(user>=connected.size() || !connected[user]) return X_ERROR_DEVICE_NOT_CONNECTED;
        last_vibration=user;return 0;
    }
    rex::X_RESULT GetKeystroke(uint32_t user,uint32_t,rex::input::X_INPUT_KEYSTROKE* output) override {
        if(user>=connected.size() || !connected[user]) return X_ERROR_DEVICE_NOT_CONNECTED;
        if(!stroke_pending[user])return X_ERROR_EMPTY;
        *output={};output->user_index=static_cast<uint8_t>(user);output->virtual_key=0x5814;
        stroke_pending[user]=false;return 0;
    }
    std::array<rex::input::X_INPUT_STATE,4> states{};
    std::array<bool,4> connected{};
    std::array<bool,4> stroke_pending{};
    uint32_t last_vibration=~0u;
private:bool keyboard_;
};
void TestPrimaryController() {
    rex::input::InputSystem input(nullptr);
    auto pad=std::make_unique<StateDriver>(false);
    auto keyboard=std::make_unique<StateDriver>(true);
    auto* physical=pad.get();auto* keys=keyboard.get();
    physical->connected={true,true,true,false};
    for(unsigned i=0;i<3;++i)physical->states[i].gamepad.buttons=0x1000u<<i;
    keys->states[0].gamepad.buttons=1;
    input.AddDriver(std::move(pad));input.AddDriver(std::move(keyboard));
    rex::input::X_INPUT_STATE state{};
    Require(input.GetState(0,&state)==0 && state.gamepad.buttons==0x1001,"Original primary input");
    const auto old_packet=state.packet_number;
    Require(input.SelectPrimaryController(1),"Select player 2 controller");
    Require(input.GetState(0,&state)==0 && state.gamepad.buttons==0x2001 && state.packet_number!=old_packet,
            "Selected pad and keyboard did not join the local profile");
    Require(input.GetState(1,&state)==0 && state.gamepad.buttons==0x1000,"Previous primary was lost or duplicated");
    Require(input.GetState(2,&state)==0 && state.gamepad.buttons==0x4000,"Unrelated slot changed");
    rex::input::X_INPUT_CAPABILITIES caps{};
    Require(input.GetCapabilities(0,0,&caps)==0 && caps.sub_type==2,"Capabilities did not follow selected pad");
    rex::input::X_INPUT_VIBRATION vibration{};
    Require(input.SetState(0,&vibration)==0 && physical->last_vibration==1,"Vibration went to the wrong pad");
    physical->stroke_pending[1]=true;
    rex::input::X_INPUT_KEYSTROKE stroke{};
    Require(input.GetKeystroke(0,0,&stroke)==0 && stroke.user_index==0,"Keystroke kept the physical slot");
    Require(input.SelectPrimaryController(0),"Reselect current primary");
    Require(input.GetState(0,&state)==0 && state.gamepad.buttons==0x2001,"Reselect reset routing");
    Require(input.SelectPrimaryController(1),"Select previous primary by its current guest slot");
    Require(input.GetState(0,&state)==0 && state.gamepad.buttons==0x1001,"Switching back routed the wrong pad");
    Require(input.SelectPrimaryController(2),"Select third pad");
    Require(!input.SelectPrimaryController(4) && !input.SelectPrimaryController(~0u),"Invalid user changed routing");
    physical->connected[2]=false;
    Require(input.GetState(0,&state)==0 && state.gamepad.buttons==1,"Detached pad left buttons held or moved keyboard");
    physical->connected[2]=true;
    Require(input.GetState(0,&state)==0 && state.gamepad.buttons==0x4001,"Selected pad did not reconnect");
}
void TestFirstStart(bool keyboard,unsigned starter) {
    using namespace rex::input;
    InputSystem input(nullptr);
    auto device=std::make_unique<StateDriver>(keyboard);
    auto* source=device.get();
    source->connected[1]=true;
    input.AddDriver(std::move(device));
    input.SelectPrimaryOnFirstStart();
    X_INPUT_STATE state{};
    source->states[starter].gamepad.buttons=X_INPUT_GAMEPAD_START;
    if(starter) {
        Require(input.GetState(1,&state)==0 && !state.gamepad.buttons,"Selecting Start leaked to unsigned player");
        source->states[1].gamepad.buttons=0; // even a short tap must reach P1
    }
    Require(input.GetState(0,&state)==0 && state.gamepad.buttons==X_INPUT_GAMEPAD_START,"Profile missed selecting Start");
    source->states[starter].gamepad.buttons=X_INPUT_GAMEPAD_A;
    source->states[1-starter].gamepad.buttons=X_INPUT_GAMEPAD_START;
    Require(input.GetState(1,&state)==0 && state.gamepad.buttons==X_INPUT_GAMEPAD_START,"Second player could not join");
    Require(input.GetState(0,&state)==0 && state.gamepad.buttons==X_INPUT_GAMEPAD_A,"Second Start stole the local profile");
}
void TestMergedPackets() {
    rex::input::InputSystem input(nullptr);
    auto pad=std::make_unique<StateDriver>(false);
    auto keyboard=std::make_unique<StateDriver>(true);
    auto* physical=pad.get();auto* keys=keyboard.get();
    physical->states[0].packet_number=1000;
    keys->states[0].packet_number=1;
    input.AddDriver(std::move(pad));input.AddDriver(std::move(keyboard));
    rex::input::X_INPUT_STATE output{};
    Require(input.GetState(0,&output)==0,"Merged initial state");
    uint32_t previous=output.packet_number;
    keys->states[0].packet_number=2;keys->states[0].gamepad.buttons=0x1000;
    Require(input.GetState(0,&output)==0 && output.gamepad.buttons==0x1000 && output.packet_number!=previous,
            "High idle pad packet hid a keyboard press");
    previous=output.packet_number;
    keys->states[0].packet_number=3;keys->states[0].gamepad.buttons=0;
    Require(input.GetState(0,&output)==0 && output.gamepad.buttons==0 && output.packet_number!=previous,
            "High idle pad packet hid a keyboard release");
    previous=output.packet_number;
    keys->states[0].packet_number=10000;
    Require(input.GetState(0,&output)==0 && output.packet_number==previous,
            "Backend packet changed an identical merged state");
    physical->states[0].packet_number=1;physical->states[0].gamepad.buttons=0x2000;
    Require(input.GetState(0,&output)==0 && output.gamepad.buttons==0x2000 && output.packet_number!=previous,
            "Backend packet reset hid a physical pad transition");
    previous=output.packet_number;
    keys->states[0].gamepad.buttons=0x1000;
    keys->states[0].gamepad.left_trigger=90;
    physical->states[0].gamepad.left_trigger=200;
    physical->states[0].gamepad.thumb_lx=-32768;
    keys->states[0].gamepad.thumb_lx=100;
    Require(input.GetState(0,&output)==0 && output.gamepad.buttons==0x3000 &&
            output.gamepad.left_trigger==200 && output.gamepad.thumb_lx==-32768 && output.packet_number!=previous,
            "Merged gamepad fields or packet changed incorrectly");
    previous=output.packet_number;
    physical->states[0].gamepad.left_trigger=201;
    Require(input.GetState(0,&output)==0 && output.gamepad.left_trigger==201 && output.packet_number!=previous,
            "Trigger-only transition did not advance packet");
    previous=output.packet_number;
    physical->states[0].gamepad.thumb_ly=-17000;
    Require(input.GetState(0,&output)==0 && output.gamepad.thumb_ly==-17000 && output.packet_number!=previous,
            "Axis-only transition did not advance packet");
    previous=output.packet_number;
    physical->connected[1]=true;
    Require(input.GetState(1,&output)==0,"Independent second player");
    Require(input.GetState(0,&output)==0 && output.packet_number==previous,"Another player changed packet identity");
    physical->connected[0]=false;keys->connected[0]=false;
    Require(input.GetState(0,&output)==X_ERROR_DEVICE_NOT_CONNECTED,"Disconnected merged controller");
    physical->connected[0]=true;keys->connected[0]=true;
    Require(input.GetState(0,&output)==0 && output.packet_number!=previous,"Reconnection retained stale identity");
}
int main() {
    try {
        uint64_t sampleFrame{};
        KeyboardState twin(cave::ParseSettings("","guwange"));
        twin.SetFocus(true);
        twin.SetKey(KeyCode("I"),true);
        Require(twin.PollFrame(++sampleFrame).thumb_ry==32767,"Right stick up");
        twin.SetKey(KeyCode("L"),true);
        twin.SetKey(KeyCode("Left"),true);
        twin.SetKey(KeyCode("W"),true);
        auto twin_sample=twin.PollFrame(++sampleFrame);
        Require(twin_sample.thumb_rx==23170 && twin_sample.thumb_ry==23170 &&
                twin_sample.buttons==4 && twin_sample.right_trigger==255,
                "Independent movement, normalized Shikigami diagonal and summon");
        twin.SetKey(KeyCode("J"),true);
        twin.SetKey(KeyCode("K"),true);
        twin_sample=twin.PollFrame(++sampleFrame);
        Require(!twin_sample.thumb_rx && !twin_sample.thumb_ry,"Opposing stick directions must cancel");
        twin.SetFocus(false);twin.SetFocus(true);
        Require(twin.PollFrame(++sampleFrame)==KeyboardSnapshot{},"Right stick survived focus loss");
        twin.SetKey(KeyCode("J"),true);twin.SetKey(KeyCode("J"),false);
        twin_sample=twin.PollFrame(++sampleFrame);
        Require(twin_sample.thumb_rx==-32767 && !twin_sample.thumb_ry,"Unsampled stick tap lost");
        Require(twin.PollFrame(sampleFrame)==twin_sample,"Same-frame stick tap changed");
        Require(twin.PollFrame(++sampleFrame)==KeyboardSnapshot{},"Stick tap failed to release");
        KeyboardState ordinary(cave::ParseSettings("","espgaluda2"));
        ordinary.SetFocus(true);ordinary.SetKey(KeyCode("I"),true);
        Require(ordinary.PollFrame(++sampleFrame)==KeyboardSnapshot{},"Axes affected existing title");
        // Both titles consume the same resolved schema, without a G2 adapter.
        for (const auto& game : {"futari","espgaluda2"}) {
            const auto shared=cave::ParseSettings("[keyboard]\nsouth=Z\n"
                "[game.futari.keyboard]\nsouth=F\n[game.espgaluda2.keyboard]\nsouth=G\n",game);
            KeyboardState game_keys(shared);
            game_keys.SetFocus(true);
            game_keys.SetKey(KeyCode(game==std::string_view("futari")?"F":"G"),true);
            Require(game_keys.PollFrame(++sampleFrame).buttons==0x1000,"Shared input ignored the selected game's INI override");
            game_keys.SetFocus(false);game_keys.SetFocus(true);
            game_keys.SetKey(KeyCode("Z"),true);
            Require(!game_keys.PollFrame(++sampleFrame).buttons,"Shared input used the base binding after a game override");
        }
        auto settings=ParseSettings("[keyboard]\nsouth=Z,Numpad0\n");
        KeyboardState keys(settings);
        keys.SetKey(90,true);
        Require(!keys.Snapshot().buttons,"Input accepted without focus");
        keys.SetFocus(true); keys.SetKey(90,true);
        Require(keys.Snapshot().buttons==0x1000,"A mapping");
        keys.SetKey(96,true); keys.SetKey(90,false);
        Require(keys.Snapshot().buttons==0x1000,"Alternate key release dropped held button");
        keys.SetKey(38,true); keys.SetKey(39,true); keys.SetKey(81,true); keys.SetKey(87,true);
        Require(keys.Snapshot().buttons==0x1009 && keys.Snapshot().left_trigger==255 &&
                keys.Snapshot().right_trigger==255,"Diagonal and triggers");
        Require(keys.Snapshot(true,96).buttons==0x1000 && !keys.Snapshot(true,96).left_trigger,
                "Repeat of one key leaked unrelated held buttons");
        Require(keys.Snapshot(false)==KeyboardSnapshot{},"Interactive overlay failed to mute keyboard");
        keys.SetFocus(false); keys.SetFocus(true);
        Require(keys.Snapshot()==KeyboardSnapshot{},"Stuck keys after refocus");
        keys.SetKey(999,true);
        Require(keys.Snapshot()==KeyboardSnapshot{},"Out-of-range key accepted");
        KeyboardState modifiers(ParseSettings("[keyboard]\nsouth=Shift\n"));
        modifiers.SetFocus(true); modifiers.SetKey(160,true); modifiers.SetKey(161,true); modifiers.SetKey(160,false);
        Require(modifiers.Snapshot().buttons==0x1000,"Left/right modifier alias lost held side");
        Require(modifiers.Snapshot(true,161).buttons==0x1000,"Modifier repeat alias mapping");
        modifiers.SetKey(161,false);
        Require(!modifiers.Snapshot().buttons,"Modifier release remained stuck");
        KeyboardState taps(ParseSettings("[keyboard]\nsouth=Z,Numpad0\n"));
        taps.SetFocus(true);
        taps.SetKey(13,true); taps.SetKey(13,false);
        Require(!taps.Snapshot().buttons,"Tap latch altered live keystroke state");
        Require(taps.PollFrame(++sampleFrame).buttons==0x10 && !taps.PollFrame(++sampleFrame).buttons,"Quick Start tap lost or persisted beyond one frame");
        taps.SetKey(90,true); Require(taps.PollFrame(++sampleFrame).buttons==0x1000,"Held key not sampled");
        taps.SetKey(90,false); Require(!taps.PollFrame(++sampleFrame).buttons,"Sampled hold release was delayed");
        taps.SetKey(90,true); taps.SetKey(90,false); taps.SetKey(96,true);
        Require(taps.PollFrame(++sampleFrame).buttons==0x1000,"Alternate key and quick tap mapping");
        taps.SetKey(96,false); Require(!taps.PollFrame(++sampleFrame).buttons,"Alternate key release remained latched");
        taps.SetKey(81,true); taps.SetKey(81,false);
        Require(taps.PollFrame(++sampleFrame).left_trigger==255 && !taps.PollFrame(++sampleFrame).left_trigger,"Quick trigger tap");
        taps.SetKey(90,true); taps.SetKey(90,false); taps.SetFocus(false); taps.SetFocus(true);
        Require(!taps.PollFrame(++sampleFrame).buttons,"Quick tap survived focus loss");
        taps.SetKey(90,true); taps.SetKey(90,false);
        Require(!taps.PollFrame(++sampleFrame,false).buttons && !taps.PollFrame(++sampleFrame).buttons,"Muted overlay replayed a stale tap");
        modifiers.SetKey(160,true); modifiers.SetKey(160,false);
        Require(modifiers.PollFrame(++sampleFrame).buttons==0x1000 && !modifiers.PollFrame(++sampleFrame).buttons,"Quick modifier alias tap");
        KeyboardState repeated(ParseSettings(""));
        repeated.SetFocus(true);
        repeated.SetKey(13,true);repeated.SetKey(13,false);
        for (int read=0;read<1000;++read)
            Require(repeated.PollFrame(100).buttons==0x10,"Repeated reads consumed a same-frame tap");
        Require(!repeated.PollFrame(101).buttons,"Tap persisted into the next guest frame");
        repeated.SetKey(13,true);repeated.SetKey(13,false);
        Require(repeated.PollFrame(101).buttons==0x10,"Second tap in a sampled frame");
        repeated.SetKey(13,true);
        Require(repeated.PollFrame(101).buttons==0x10,"A new held press replaced a tap");
        repeated.SetKey(13,false);
        Require(!repeated.PollFrame(101).buttons,"Old tap delayed a new sampled hold's release");
        repeated.SetKey(90,true);
        Require(repeated.PollFrame(101).buttons==0x1000,"Held key within a sampled frame");
        repeated.SetKey(90,false);
        Require(!repeated.PollFrame(101).buttons,"A sampled hold release waited for a frame");
        repeated.SetKey(81,true);repeated.SetKey(81,false);
        Require(repeated.PollFrame(101).left_trigger==255 &&
                repeated.PollFrame(101).left_trigger==255 &&
                !repeated.PollFrame(102).left_trigger,"Same-frame trigger tap");
        repeated.SetKey(13,true);repeated.SetKey(13,false);
        Require(repeated.PollFrame(102).buttons==0x10,"Tap after a frame transition");
        Require(!repeated.PollFrame(102,false).buttons && !repeated.PollFrame(102).buttons,
                "Overlay mute replayed a frame-latched tap");
        const auto epoch=rex::input::GuestInputFrame();
        rex::input::AdvanceGuestInputFrame();
        Require(rex::input::GuestInputFrame()==epoch+1,"Guest input epoch did not advance");
        Require(ApplyDeadzone(1000,-1000,.2)==std::pair<int16_t,int16_t>{},"Deadzone center");
        Require(ApplyDeadzone(32767,0,.2)==std::pair<int16_t,int16_t>{32767,0},"Positive full scale");
        Require(ApplyDeadzone(-32768,0,.2)==std::pair<int16_t,int16_t>{-32768,0},"Negative full scale");
        auto diagonal=ApplyDeadzone(32767,32767,.2);
        Require(std::abs(diagonal.first-diagonal.second)<=1 && diagonal.first>23000 && diagonal.first<23200,"Radial diagonal");
        auto half=ApplyDeadzone(16384,0,.2);
        Require(half.first>12200 && half.first<12400 && !half.second,"Continuous deadzone rescaling");
        for (auto [name,code] : std::initializer_list<std::pair<const char*,uint16_t>>{
                {"Return",13},{"Z",90},{"Up",38},{"Backspace",8},{"Numpad0",96},{"F12",123}})
            Require(static_cast<uint16_t>(rex::ui::ParseVirtualKey(name))==KeyCode(name) && KeyCode(name)==code,"SDK key mismatch");
        settings.gamepad_enabled=false;
        auto input=CreateConfiguredInput(settings,false);
        auto* concrete=static_cast<rex::input::InputSystem*>(input.get());
        rex::input::X_INPUT_STATE state{};
        rex::input::X_INPUT_CAPABILITIES caps{};
        Require(concrete->GetCapabilities(0,0,&caps)==0 && caps.type==1,"Keyboard controller capabilities");
        Require(!caps.gamepad.thumb_rx && !caps.gamepad.thumb_ry,"Existing keyboard advertised new axes");
        auto guwange_settings=cave::ParseSettings("[gamepad]\nenabled=false\n","guwange");
        auto guwange_input=CreateConfiguredInput(guwange_settings,false);
        auto* guwange_concrete=static_cast<rex::input::InputSystem*>(guwange_input.get());
        rex::input::X_INPUT_CAPABILITIES guwange_caps{};
        Require(guwange_concrete->GetCapabilities(0,0,&guwange_caps)==0 &&
                guwange_caps.gamepad.thumb_rx==32767 && guwange_caps.gamepad.thumb_ry==32767,
                "Guwange keyboard right-stick capabilities missing");
        Require(concrete->GetState(0,&state)==0 && !static_cast<uint16_t>(state.gamepad.buttons),"Unfocused controller state");
        Require(concrete->GetState(1,&state)!=0,"Phantom second controller");
        const auto cabinet=cave::ParseSettings("[gamepad]\nenabled=false\n[keyboard_p2]\nstart=2\nright=Numpad6\nsouth=B\n"
                                              "[game.futari.keyboard_p2]\nsouth=Numpad0\n","futari");
        auto cabinet_input=CreateConfiguredInput(cabinet,false);
        auto* cabinet_system=static_cast<rex::input::InputSystem*>(cabinet_input.get());
        Require(cabinet_system->GetState(1,&state)==0 && cabinet_system->GetCapabilities(1,0,&caps)==0 &&
                cabinet_system->GetState(2,&state)!=0,"Configured P2 keyboard did not occupy exactly the second slot");
        KeyboardState p1(cabinet),p2(cabinet,true);
        for(auto* player:{&p1,&p2}) {
            player->SetFocus(true);
            for(const auto key:{"Left","Z","2","Numpad6","Numpad0"})player->SetKey(KeyCode(key),true);
        }
        Require(p1.PollFrame(1).buttons==0x1004 && p2.PollFrame(1).buttons==0x1018,
                "Simultaneous cabinet start, opposite directions and shots were not independent");
        p2.SetKey(KeyCode("Numpad0"),false);p2.SetKey(KeyCode("B"),true);
        Require(p2.PollFrame(2).buttons==0x18 && p1.PollFrame(2).buttons==0x1004,
                "Game override, P2 shot release or P1 held state was lost");
        bool rejected{};
        try {CreateConfiguredInput(settings,true);} catch (const std::runtime_error&) {rejected=true;}
        Require(rejected,"Tool mode allowed player input initialization");
        rex::input::InputSystem merged(nullptr);
        merged.AddDriver(std::make_unique<KeystrokeDriver>(true));
        merged.AddDriver(std::make_unique<KeystrokeDriver>(false));
        rex::input::X_INPUT_KEYSTROKE stroke{};
        Require(merged.GetKeystroke(0,0,&stroke)==0 && static_cast<uint16_t>(stroke.virtual_key)==0x5800,
                "Idle driver suppressed another controller's keystroke");
        TestMergedPackets();
        TestPrimaryController();
        for(bool keyboard:{false,true})for(unsigned starter:{0u,1u})TestFirstStart(keyboard,starter);
        std::cout<<"Input regressions passed; no SDL gamepad, audio or window initialized\n";
        return 0;
    } catch (const std::exception& error) {std::cerr<<error.what()<<'\n'; return 2;}
}
