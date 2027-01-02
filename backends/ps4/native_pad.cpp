#include "native_pad.h"
#include "input/keyboard_config.h"
#include "input/sdl_gamepad.h"
#include "native_diagnostics.h"
#include "native_time.h"
#include "native_user.h"
#include "native_video.h"
#include "native_resident_gpu.h"
#include "common/virtual_key.h"
#include "diagnostics/monotonic_clock.h"
#include <cinttypes>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>

#define KT_SYSV __attribute__((sysv_abi))

namespace {
constexpr int kArgument = static_cast<int>(0x80920001u);
constexpr int kPort = static_cast<int>(0x80920002u);
constexpr int kHandle = static_cast<int>(0x80920003u);
constexpr int kOpened = static_cast<int>(0x80920004u);
constexpr int kNotInitialized = static_cast<int>(0x80920005u);
constexpr int kFatal = static_cast<int>(0x809200ffu);
struct PadData {
    std::uint32_t buttons{};
    std::uint8_t left_x = 128, left_y = 128, right_x = 128, right_y = 128;
    std::uint8_t l2{}, r2{}, analog_padding[2]{};
    float orientation[4]{0, 0, 0, 1}, acceleration[3]{}, angular_velocity[3]{};
    std::uint8_t touch[24]{};
    std::uint8_t connected{}, alignment[3]{};
    std::uint64_t timestamp{};
    std::uint8_t extension[16]{}, connected_count{}, reserved[2]{}, unique_size{}, unique[12]{};
};
static_assert(sizeof(PadData) == 120 && offsetof(PadData, connected) == 76 &&
              offsetof(PadData, timestamp) == 80 && offsetof(PadData, connected_count) == 104);
struct ControllerInformation {
    float touch_density{};
    std::uint16_t touch_width{}, touch_height{};
    std::uint8_t dead_zone_left{}, dead_zone_right{}, connection_type{}, connected_count{}, connected{}, padding[3]{};
    std::int32_t device_class{};
    std::uint8_t reserved[8]{};
};
static_assert(sizeof(ControllerInformation) == 28 && offsetof(ControllerInformation, device_class) == 16);

struct Keyboard {
    kt::input::KeyboardBindings bindings = kt::input::DefaultKeyboardBindings();
    void* owner{};
    bool focused{};
    std::array<bool, 256> keys{};
    // Dirty notification requests a fresh sample. It does not extend a press;
    // button state below follows real down/up, like the Xbox 360 input path.
    std::uint32_t pending{};
    unsigned diagnostic_tap_ms{};
    unsigned diagnostic_circle_hold_ms{};
    std::uint32_t diagnostic_hold_button{0x2000};
    std::array<std::uint64_t, 256> pulse_until{};
    std::uint32_t mouse_left_binding{};
    std::uint32_t Binding(unsigned key) const {
        if (key == cave::key::MouseLeft) { return mouse_left_binding; }
        if (key == 'H' && diagnostic_circle_hold_ms) { return diagnostic_hold_button; }
        return key < bindings.size() ? bindings[key] : 0;
    }
    void Focus(void* window, bool active) {
        if (owner != window) { return; }
        focused = active;
        if (!active) { keys.fill(false); pulse_until.fill(0); pending = 0; }
    }
    void Key(void* window, unsigned key, bool down, std::uint64_t now = kt::diagnostics::MonotonicMicroseconds() / 1000) {
        if (window == owner && focused && key < keys.size()) {
            if (down && !keys[key]) {
                pending |= Binding(key);
                // The explicit confirmation diagnostic also supports one
                // bounded firing hold. Normal H retains its short confirmation
                // duration; Shift+H is useful when CU can only send tap edges.
                // This never exists in ordinary input (diagnostic default 0).
                const bool circle = key=='H' && diagnostic_circle_hold_ms;
                const bool shift = keys[cave::key::Shift] || keys[cave::key::LeftShift] || keys[cave::key::RightShift];
                const auto duration=circle ? (shift ? 30000u : diagnostic_circle_hold_ms) : diagnostic_tap_ms;
                if (duration) { pulse_until[key] = now + duration; }
            }
            keys[key] = down;
        }
    }
    void Acknowledge() { pending = 0; }
    std::uint32_t Buttons(std::uint64_t now = kt::diagnostics::MonotonicMicroseconds() / 1000) const {
        if (!focused) { return 0; }
        std::uint32_t result = 0;
        for (unsigned key = 0; key < keys.size(); ++key) {
            if (keys[key] || pulse_until[key] > now) { result |= Binding(key); }
        }
        return result;
    }
};
void Translate(PadData& output, const kt::input::GamepadSnapshot& input) {
    output.buttons |= input.buttons;
    output.l2=input.l2; output.r2=input.r2;
    output.left_x=input.left_x; output.left_y=input.left_y;
    output.right_x=input.right_x; output.right_y=input.right_y;
}
std::uint32_t StickDirections(const kt::input::GamepadSnapshot& input) {
    // Some arcade sticks send their lever as the left analog stick. A real
    // D-pad takes precedence on each axis. SDL already applied the deadzone.
    std::uint32_t mask{};
    if (!(input.buttons & 0xa0)) {
        if (input.left_x < 64) mask |= 0x80;
        if (input.left_x > 191) mask |= 0x20;
    }
    if (!(input.buttons & 0x50)) {
        if (input.left_y < 64) mask |= 0x10;
        if (input.left_y > 191) mask |= 0x40;
    }
    return mask;
}
struct History {
    std::array<PadData, 64> samples{};
    std::size_t first{}, count{};
    PadData latest{};
    void Push(const PadData& value) {
        latest = value;
        if (count == samples.size()) { first = (first + 1) % samples.size(); --count; }
        samples[(first + count) % samples.size()] = value; ++count;
    }
    int Read(PadData* output, int capacity) {
        // Single-report polling must not chase up to a second of retained input.
        // Also retire history so a later multi-report read cannot replay it.
        if (capacity == 1) { *output = latest; first = count = 0; return 1; }
        const auto number = (std::min)(count, static_cast<std::size_t>(capacity));
        for (std::size_t i = 0; i < number; ++i) { output[i] = samples[(first + i) % samples.size()]; }
        first = (first + number) % samples.size(); count -= number;
        return static_cast<int>(number);
    }
};
struct PadPort {
    kt::input::KeyboardBindings keyboard_bindings{};
    Keyboard keyboard;
    bool keyboard_enabled{};
    bool left_stick_as_dpad{},solo_auto{};
    History history;
    int handle{};
    int source = -2;
    std::uint32_t source_device{};
    std::uint8_t connections{};
    unsigned logged_read_changes{};
    std::uint32_t last_read_buttons{};
    void Sample(const kt::input::GamepadSnapshot& physical,bool changes_only) {
        PadData output{};
        int selected = keyboard_enabled && keyboard.owner ? -1 : -2;
        if (physical.device) selected=-3;
        output.connected = selected != -2;
        if (selected != source || physical.device!=source_device) {
            if (output.connected && connections != 255 && (!solo_auto || source==-2)) { ++connections; }
            source = selected;
            source_device=physical.device;
            std::printf("{\"event\":\"native_pad_source\",\"backend\":\"%s\",\"sdl_instance\":%u,\"connected\":%s}\n", selected==-3?"sdl":"keyboard", physical.device, output.connected ? "true" : "false");
        }
        output.connected_count = connections;
        // Both backends respect this runtime's focus. No global keyboard state.
        if (keyboard.focused) {
            if (physical.device) {
                Translate(output, physical);
                if (left_stick_as_dpad) output.buttons |= StickDirections(physical);
            }
            const auto keys = keyboard.Buttons();
            output.buttons |= keys;
            if (keys & 0x100) { output.l2 = 255; }
            if (keys & 0x200) { output.r2 = 255; }
        }
        output.timestamp = NativeProcessMicroseconds();
        // A history read refreshes SDL too: a release or stick movement can
        // arrive between the periodic sampler and the game's read. Keep an
        // unchanged poll from manufacturing a new history report.
        const auto& previous = history.latest;
        if (changes_only && output.buttons == previous.buttons &&
            output.left_x == previous.left_x && output.left_y == previous.left_y &&
            output.right_x == previous.right_x && output.right_y == previous.right_y &&
            output.l2 == previous.l2 && output.r2 == previous.r2 &&
            output.connected == previous.connected && output.connected_count == previous.connected_count) {
            return;
        }
        history.Push(output);
    }
};
struct PadState {
    const std::thread::id host_main_thread = std::this_thread::get_id();
    bool host_prepared{};
    std::array<PadPort,2> ports;
    std::mutex mutex;
    std::condition_variable condition;
    kt::input::SdlGamepad gamepad;
    std::array<kt::input::GamepadSnapshot,2> physical{};
    bool synthetic_input{},second_enabled{};
    std::thread sampler;
    bool initialized{}, stopping{};
    int next = 1;
    unsigned logged_window_edges{};
    std::uint32_t mouse_left_binding{};
    unsigned diagnostic_tap_ms{};
    unsigned diagnostic_circle_hold_ms{};
    std::uint32_t diagnostic_hold_button{0x2000};
    PadState() {
        ports[0].keyboard_enabled=true;
        ports[0].keyboard_bindings=kt::input::DefaultKeyboardBindings();
    }
    void Sample(bool changes_only=false,unsigned port=0) {
        if(!synthetic_input)physical[port]=gamepad.Poll(port);
        ports[port].Sample(physical[port],changes_only);
    }
    void JoinSecondPlayer() {
        if (second_enabled) return;
        ConfigureNativeSecondUser(true);
        second_enabled=true;
        std::puts("{\"event\":\"native_second_player_joined\"}");
    }
    void SampleAll() {
        if (!synthetic_input)physical=gamepad.PollAll();
        if ((physical[1].buttons | physical[1].pending) & kt::input::kPrimarySelectionButtons)
            JoinSecondPlayer();
        ports[0].Sample(physical[0],false);
        if(second_enabled)ports[1].Sample(physical[1],false);
    }
    PadPort* Find(int handle) {
        if(handle)for(auto& port:ports)if(port.handle==handle)return &port;
        return nullptr;
    }
    ~PadState() {
        { std::lock_guard lock(mutex); stopping = true; condition.notify_all(); }
        if (sampler.joinable()) { sampler.join(); }
    }
};
// Constructed before main: function-local video/window state is destroyed first.
// The sampler is joined while this object's lock, clock and DLL are still alive.
PadState pad_state;
PadState& State() { return pad_state; }
void SetKeyboardBindings(const kt::input::KeyboardBindings& bindings) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (state.initialized || state.ports[0].keyboard.owner) { throw std::runtime_error("Input config must be loaded before the pad/window starts"); }
    if (state.diagnostic_circle_hold_ms && bindings['H']) { throw std::runtime_error("Input config key H conflicts with diagnostic Circle hold"); }
    state.ports[0].keyboard_bindings = bindings;
}
int Initialize(const void* caller) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (state.initialized) { return 0; }
    if (!state.host_prepared && std::this_thread::get_id() != state.host_main_thread) { return kFatal; }
    try {
        if (!state.synthetic_input) state.gamepad.Initialize();
        state.SampleAll();
        state.sampler = std::thread([&state] {
            std::unique_lock gate(state.mutex);
            auto next = std::chrono::steady_clock::now();
            while (!state.stopping) {
                next += std::chrono::nanoseconds(16666667);
                if (state.condition.wait_until(gate, next, [&] { return state.stopping; })) { break; }
                state.SampleAll();
                if (next < std::chrono::steady_clock::now()) { next = std::chrono::steady_clock::now(); }
            }
        });
    } catch (const std::exception& error) {
        std::fprintf(stderr,"Pad initialization: %s\n",error.what()); return kFatal;
    } catch (...) {
        return kFatal;
    }
    state.initialized = true;
    TraceNativeApi("scePadInit", 0, caller);
    return 0;
}
int Open(int user, int type, int index, const void* parameter, const void* caller) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (!state.initialized) { return kNotInitialized; }
    if (user == -1 || user == 0xff) { return static_cast<int>(0x809b0001u); }
    const bool second=user==kNativeSecondUser && state.second_enabled;
    if ((user!=kNativePrimaryUser && !second) || !NativeUserInitialized()) { return static_cast<int>(0x809b0081u); }
    auto& port=state.ports[second?1:0];
    if (type != 0 || index != 0) { return kPort; }
    if (parameter) { UnsupportedApi("scePadOpen_parameter", reinterpret_cast<std::uintptr_t>(parameter), caller); }
    if (port.handle) { return kOpened; }
    if (state.next == (std::numeric_limits<int>::max)()) { return kFatal; }
    port.keyboard.Acknowledge();
    state.gamepad.ClearPending(second?1:0);
    port.history = {};
    state.Sample(false,second?1:0);
    port.handle = state.next++;
    TraceNativeApi("scePadOpen", static_cast<unsigned>(port.handle), caller);
    return port.handle;
}
int Close(int handle) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (!state.initialized) { return kNotInitialized; }
    auto* port=state.Find(handle);
    if (!port) { return kHandle; }
    port->keyboard.Acknowledge();
    state.gamepad.ClearPending(port==&state.ports[0]?0:1);
    port->handle = 0;
    port->history = {};
    return 0;
}
int ReadReports(PadState& state, PadData* output, int count, bool latest,unsigned index=0) { // mutex held
    auto& port=state.ports[index];
    const bool edge = port.keyboard.pending != 0 || state.gamepad.HasPending(index);
    state.Sample(!edge && count > 1,index);
    const auto reports = port.history.Read(output, latest ? 1 : count);
    if (edge) {
        port.keyboard.Acknowledge();
        state.gamepad.Acknowledge(state.physical[index]);
    }
    if (reports && output[reports - 1].buttons != port.last_read_buttons) {
        port.last_read_buttons = output[reports - 1].buttons;
        if (port.logged_read_changes < 64) {
            ++port.logged_read_changes;
            const auto& sample=output[reports-1];
            std::printf("{\"event\":\"native_pad_read_buttons\",\"player\":%u,\"buttons\":%u,\"left\":[%u,%u],\"right\":[%u,%u],\"reports\":%d,\"timestamp_us\":%" PRIu64 "}\n",
                index+1, sample.buttons, unsigned(sample.left_x), unsigned(sample.left_y),
                unsigned(sample.right_x), unsigned(sample.right_y), reports, sample.timestamp);
        }
    }
    return latest ? 0 : reports;
}
int Read(int handle, PadData* output, int count, bool latest) {
    // Sleep before taking the pad lock/sampling, so Windows/SDL can keep
    // collecting fresh input while the driver paces this frame.
    if (auto* gpu = CurrentNativeResidentGpu()) gpu->PaceInput();
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (!state.initialized) { return kNotInitialized; }
    auto* port=state.Find(handle);
    if (!port) { return kHandle; }
    if (!output || count < 1 || count > 64) { return kArgument; }
    return ReadReports(state, output, count, latest,port==&state.ports[0]?0:1);
}
int Information(int handle, ControllerInformation* output) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (!state.initialized) { return kNotInitialized; }
    auto* port=state.Find(handle);
    if (!port) { return kHandle; }
    if (!output) { return kArgument; }
    ControllerInformation value{};
    value.connected = port->history.latest.connected;
    value.connected_count = port->history.latest.connected_count;
    *output = value; return 0;
}
int KT_SYSV PadInit() { return Initialize(__builtin_return_address(0)); }
int KT_SYSV PadOpen(int user, int type, int index, const void* parameter) { return Open(user, type, index, parameter, __builtin_return_address(0)); }
int KT_SYSV PadClose(int handle) { return Close(handle); }
int KT_SYSV PadRead(int handle, PadData* output, int count) { return Read(handle, output, count, false); }
int KT_SYSV PadReadState(int handle, PadData* output) { return Read(handle, output, 1, true); }
int KT_SYSV PadInformation(int handle, ControllerInformation* output) { return Information(handle, output); }
}

void ReadNativePadForPs2(void*, unsigned port, std::uint32_t* buttons, std::uint8_t* axes) noexcept {
    if (port>1) return;
    try {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        if (port==1 && !state.second_enabled)return;
        PadData input;
        ReadReports(state,&input,1,true,port);
        *buttons=input.buttons;
        axes[0]=input.right_x; axes[1]=input.right_y;
        axes[2]=input.left_x; axes[3]=input.left_y;
    } catch (...) {
        // A failed device report is neutral for this sample.
    }
}

#ifndef _WIN32
// SDL initializes joystick ownership on the UI thread before the guest starts.
void PrepareNativePadHost() {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    state.gamepad.Initialize();
    state.host_prepared = true;
}
#endif
void NativePadAttachWindow(void* window) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (!window || state.ports[0].keyboard.owner) { UnsupportedApi("native_pad_window_owner", reinterpret_cast<std::uintptr_t>(window), nullptr); }
    for(auto& port:state.ports) {
        port.keyboard={}; port.keyboard.owner=window;
        port.keyboard.bindings=port.keyboard_bindings;
    }
    state.gamepad.Focus(false);
    state.ports[0].keyboard.mouse_left_binding = state.mouse_left_binding;
    state.ports[0].keyboard.diagnostic_tap_ms = state.diagnostic_tap_ms;
    state.ports[0].keyboard.diagnostic_circle_hold_ms = state.diagnostic_circle_hold_ms;
    state.ports[0].keyboard.diagnostic_hold_button = state.diagnostic_hold_button;
}
void NativePadDetachWindow(void* window) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (state.ports[0].keyboard.owner == window) {
        for(auto& port:state.ports) {port.keyboard={};port.history={};}
        state.gamepad.Focus(false);
        if (state.initialized) { state.SampleAll(); }
    }
}
void NativePadWindowFocus(void* window, bool focused) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (state.ports[0].keyboard.owner != window) { return; }
    for(auto& port:state.ports)port.keyboard.Focus(window, focused);
    state.gamepad.Focus(focused);
    if (!focused) {
        for(auto& port:state.ports)port.history={};
        if (state.initialized) { state.SampleAll(); }
    }
}
std::uint32_t NativePadWindowKey(void* window, unsigned key, bool down) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    const auto binding = state.ports[0].keyboard.Binding(key);
    const bool changed = window == state.ports[0].keyboard.owner && state.ports[0].keyboard.focused && key < state.ports[0].keyboard.keys.size() &&
        state.ports[0].keyboard.keys[key] != down;
    state.ports[0].keyboard.Key(window, key, down);
    if (down && changed && (binding & kt::input::kPrimarySelectionButtons)) state.gamepad.PrimaryKeyboardPressed();
    if (state.ports[1].keyboard_enabled) {
        if (down && changed && (state.ports[1].keyboard.Binding(key) & kt::input::kPrimarySelectionButtons))
            state.JoinSecondPlayer();
        state.ports[1].keyboard.Key(window,key,down);
    }
    if (binding && changed && state.logged_window_edges < 64) {
        ++state.logged_window_edges;
        std::printf("{\"event\":\"native_pad_window_edge\",\"source\":\"%s\",\"binding\":%u,\"down\":%s,\"timestamp_us\":%" PRIu64 "}\n",
            key == cave::key::MouseLeft ? "mouse_left" : "keyboard", binding, down ? "true" : "false", NativeProcessMicroseconds());
    }
    return changed ? binding | (state.second_enabled?state.ports[1].keyboard.Binding(key):0u) : 0u;
}
bool ConfigureNativePadMouseLeft(std::wstring_view button) {
    constexpr std::pair<std::wstring_view, std::uint32_t> bindings[] = {
        {L"none", 0}, {L"cross", 0x4000}, {L"circle", 0x2000}, {L"square", 0x8000},
        {L"triangle", 0x1000}, {L"options", 8}, {L"touchpad", 0x100000}};
    for (const auto& [name, mask] : bindings) {
        if (button != name) { continue; }
        auto& state = State(); std::lock_guard lock(state.mutex);
        if (state.initialized || state.ports[0].keyboard.owner) { return false; }
        state.mouse_left_binding = mask;
        std::printf("{\"event\":\"native_pad_input_binding\",\"source\":\"mouse_left\",\"binding\":%u,\"physical_edges_only\":true}\n", mask);
        return true;
    }
    return false;
}
bool NativePadMouseLeftMapped() {
    auto& state = State(); std::lock_guard lock(state.mutex);
    return state.mouse_left_binding != 0;
}
void ConfigureNativePadKeyboard(const std::filesystem::path& path) {
    const auto bindings = kt::input::LoadKeyboardConfig(path);
    SetKeyboardBindings(bindings);
    std::puts("{\"event\":\"native_pad_keyboard_config\",\"loaded\":true,\"restart_required\":true}");
    for (unsigned key = 0; key < bindings.size(); ++key) {
        if (bindings[key]) { std::printf("{\"event\":\"native_pad_keyboard_binding\",\"virtual_key\":%u,\"button\":%u}\n", key, bindings[key]); }
    }
}
void ConfigureNativePadSettings(const kt::input::KeyboardBindings& bindings, bool gamepad, double deadzone,
                                const kt::input::KeyboardBindings& second,bool swap_players,bool left_stick_as_dpad,bool solo,unsigned shift) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (state.initialized || state.ports[0].keyboard.owner) { throw std::runtime_error("Input config must precede pad/window initialization"); }
    if (state.diagnostic_circle_hold_ms && bindings['H']) { throw std::runtime_error("Input config key H conflicts with diagnostic Circle hold"); }
    state.ports[0].solo_auto=solo;
    state.gamepad.Configure(gamepad, deadzone,swap_players,solo,shift);
    state.gamepad.SelectPrimaryOnFirstPress();
    for(auto& port:state.ports)port.left_stick_as_dpad=left_stick_as_dpad;
    state.ports[1].keyboard_enabled=!solo && std::ranges::any_of(second,[](auto mask){return mask!=0;});
    state.second_enabled=false;
    ConfigureNativeSecondUser(false);
    state.ports[1].keyboard_bindings=solo?kt::input::KeyboardBindings{}:second;
    state.ports[0].keyboard_bindings = bindings;
    std::printf("{\"event\":\"native_pad_collection_settings\",\"gamepad\":%s,\"deadzone\":%.6f}\n", gamepad ? "true" : "false", deadzone);
}
bool ConfigureNativeDiagnosticTaps(unsigned milliseconds) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (milliseconds > 500 || state.initialized || state.ports[0].keyboard.owner) { return false; }
    state.diagnostic_tap_ms = milliseconds;
    std::printf("{\"event\":\"native_pad_diagnostic_taps\",\"milliseconds\":%u,\"changes_game_coin_counter\":false}\n", milliseconds);
    return true;
}
static bool ConfigureNativeDiagnosticHold(unsigned milliseconds, bool cross) {
    auto& state = State(); std::lock_guard lock(state.mutex);
    if (milliseconds > 2000 || state.initialized || state.ports[0].keyboard.owner || (milliseconds && state.ports[0].keyboard_bindings['H'])) { return false; }
    state.diagnostic_circle_hold_ms = milliseconds;
    state.diagnostic_hold_button = cross ? 0x4000 : 0x2000;
    std::printf("{\"event\":\"native_pad_diagnostic_%s_hold\",\"trigger\":\"H\",\"milliseconds\":%u,\"shift_hold_ms\":%u,\"changes_game_state_directly\":false}\n", cross ? "cross" : "circle", milliseconds, milliseconds ? 30000u : 0u);
    return true;
}
bool ConfigureNativeDiagnosticCircleHold(unsigned milliseconds) { return ConfigureNativeDiagnosticHold(milliseconds,false); }
bool ConfigureNativeDiagnosticCrossHold(unsigned milliseconds) { return ConfigureNativeDiagnosticHold(milliseconds,true); }
std::uint64_t ResolvePadImport(std::string_view identifier, std::string_view library, std::string_view module) {
    if (library != "libScePad" || module != "libScePad") { return 0; }
    const auto id = identifier.substr(0, identifier.find('#'));
    if (id == "hv1luiJrqQM") { return reinterpret_cast<std::uint64_t>(&PadInit); }
    if (id == "xk0AcarP3V4") { return reinterpret_cast<std::uint64_t>(&PadOpen); }
    if (id == "6ncge5+l5Qs") { return reinterpret_cast<std::uint64_t>(&PadClose); }
    if (id == "q1cHNfGycLI") { return reinterpret_cast<std::uint64_t>(&PadRead); }
    if (id == "YndgXqQVV7c") { return reinterpret_cast<std::uint64_t>(&PadReadState); }
    if (id == "gjP9-KQzoUk") { return reinterpret_cast<std::uint64_t>(&PadInformation); }
    return 0;
}
bool PadSelfTest() {
    // Deterministic ABI/history checks must not depend on plugged-in hardware.
    State().synthetic_input=true;
    int passed = 0; bool okay = true;
    const auto check = [&](bool result, const char* name) {
        std::printf("{\"event\":\"pad_self_test_case\",\"name\":\"%s\",\"passed\":%s}\n", name, result ? "true" : "false");
        okay &= result; if (result) { ++passed; }
    };
    check(Read(1, nullptr, 1, false) == kNotInitialized, "before_initialization");
    {
        std::array<PadPort,2> ports{};
        kt::input::GamepadSnapshot lever{};
        lever.device=1;
        for(auto& port:ports)port.keyboard.focused=true;
        ports[1].left_stick_as_dpad=true;
        for(const auto [x,y,buttons]:std::array<std::array<unsigned,3>,6>{{
                {0,128,0x80},{255,128,0x20},{128,0,0x10},{128,255,0x40},
                {255,0,0x30},{132,124,0}}}) {
            lever.left_x=x; lever.left_y=y;
            ports[0].Sample(lever,false);ports[1].Sample(lever,false);
            check(ports[0].history.latest.buttons==0 && ports[1].history.latest.buttons==buttons &&
                  ports[1].history.latest.left_x==x && ports[1].history.latest.left_y==y,
                  "arcade_lever_directions_follow_the_correct_port");
        }
        lever.left_x=0; lever.left_y=255; lever.buttons=0x4020;
        ports[1].Sample(lever,false);
        check(ports[1].history.latest.buttons==0x4060,"dpad_overrides_opposite_lever_axis_and_keeps_shot");
    }
    Keyboard keyboard; int owner{}, other{}; keyboard.owner = &owner;
    keyboard.Key(&owner, 'Z', true); keyboard.Focus(&owner, true); keyboard.Key(&other, 'X', true);
    check(keyboard.Buttons() == 0, "owned_focused_input_only");
    keyboard.Key(&owner, 'Z', true); keyboard.Key(&owner, cave::key::Up, true);
    check(keyboard.Buttons() == 0x4010, "keyboard_bindings");
    keyboard.Focus(&owner, false); keyboard.Focus(&owner, true);
    Keyboard mouse; mouse.owner = &owner; mouse.Focus(&owner, true);
    mouse.Key(&owner, cave::key::MouseLeft, true); mouse.Key(&owner, cave::key::MouseLeft, false);
    check(!mouse.Buttons() && !mouse.pending, "mouse_left_disabled_by_default");
    mouse.mouse_left_binding = 0x1000;
    mouse.Key(&owner, cave::key::MouseLeft, true); mouse.Acknowledge();
    const bool mouse_held = mouse.Buttons() == 0x1000 && !mouse.pending;
    mouse.Key(&owner, cave::key::MouseLeft, false);
    check(mouse_held && !mouse.Buttons(), "mouse_mapping_preserves_real_hold_and_release");
    mouse.Key(&other, cave::key::MouseLeft, true);
    const bool foreign_dropped = !mouse.Buttons();
    mouse.Key(&owner, cave::key::MouseLeft, true); mouse.Focus(&owner, false); mouse.Focus(&owner, true);
    check(foreign_dropped && !mouse.Buttons() && !mouse.pending, "mouse_focus_and_foreign_window_guard");
    check(keyboard.Buttons() == 0, "focus_loss_releases_keys");
    Keyboard diagnostic; diagnostic.owner = &owner; diagnostic.Focus(&owner, true); diagnostic.diagnostic_tap_ms = 120;
    diagnostic.Key(&owner, 'V', true, 1000); diagnostic.Key(&owner, 'V', false, 1002); diagnostic.Acknowledge();
    check(diagnostic.Buttons(1119) == 0x1000 && diagnostic.Buttons(1120) == 0, "diagnostic_taps_have_explicit_wall_clock_duration_not_frame_count");
    diagnostic.Key(&owner, 'H', true, 1130); diagnostic.Key(&owner, 'H', false, 1132); diagnostic.Acknowledge();
    const bool hold_disabled=diagnostic.Buttons(1133)==0;
    diagnostic.diagnostic_circle_hold_ms=1500;
    diagnostic.Key(&owner, 'H', true, 1200); diagnostic.Key(&owner, 'H', false, 1202);
    diagnostic.Key(&owner, cave::key::Right, true, 1200); diagnostic.Key(&owner, cave::key::Right, false, 1202); diagnostic.Acknowledge();
    check(hold_disabled && diagnostic.Buttons(1319)==0x2020 && diagnostic.Buttons(1320)==0x2000 &&
        diagnostic.Buttons(2699)==0x2000 && diagnostic.Buttons(2700)==0, "diagnostic_circle_hold_is_opt_in_and_does_not_lengthen_navigation");
    diagnostic.Key(&owner, cave::key::LeftShift, true, 3000); diagnostic.Key(&owner, 'H', true, 3010);
    diagnostic.Key(&owner, 'H', false, 3012); diagnostic.Key(&owner, cave::key::LeftShift, false, 3013); diagnostic.Acknowledge();
    check(diagnostic.Buttons(33009)==0x2000 && diagnostic.Buttons(33010)==0,
        "diagnostic_shift_circle_hold_has_a_bounded_wall_clock_deadline");
    diagnostic.Key(&owner, 'H', true, 34000); diagnostic.Key(&owner, 'H', false, 34002); diagnostic.Acknowledge();
    check(diagnostic.Buttons(35499)==0x2000 && diagnostic.Buttons(35500)==0,
        "ordinary_diagnostic_confirmation_keeps_its_short_duration");
    diagnostic.Key(&owner, cave::key::Shift, true, 36000); diagnostic.Key(&owner, 'H', true, 36010);
    diagnostic.Key(&owner, 'H', false, 36012); diagnostic.Key(&owner, cave::key::Shift, false, 36013); diagnostic.Acknowledge();
    diagnostic.Key(&owner, 'H', true, 36100); diagnostic.Key(&owner, 'H', false, 36102); diagnostic.Acknowledge();
    check(diagnostic.Buttons(37599)==0x2000 && diagnostic.Buttons(37600)==0,
        "ordinary_h_can_shorten_an_existing_diagnostic_long_hold");
    diagnostic.Key(&owner, cave::key::RightShift, true, 38000); diagnostic.Key(&owner, 'H', true, 38010);
    diagnostic.Focus(&owner, false); diagnostic.Focus(&owner, true);
    check(diagnostic.Buttons(38011)==0, "focus_loss_clears_the_diagnostic_long_hold_and_modifiers");
    Keyboard ordinary; ordinary.owner=&owner; ordinary.Focus(&owner,true);
    ordinary.Key(&owner,cave::key::Shift,true,40000); ordinary.Key(&owner,'H',true,40001);
    ordinary.Key(&owner,'H',false,40002); ordinary.Key(&owner,cave::key::Shift,false,40003); ordinary.Acknowledge();
    check(ordinary.Buttons(40004)==0, "shift_h_remains_unbound_when_circle_diagnostic_is_disabled");
    Keyboard cross; cross.owner=&owner; cross.Focus(&owner,true);
    cross.diagnostic_hold_button=0x4000;
    cross.Key(&owner,'H',true,41000); cross.Key(&owner,'H',false,41002); cross.Acknowledge();
    check(cross.Buttons(41003)==0, "cross_diagnostic_button_alone_does_not_enable_hold");
    cross.diagnostic_circle_hold_ms=1500;
    cross.Key(&owner,'H',true,42000); cross.Key(&owner,'H',false,42002); cross.Acknowledge();
    check(cross.Buttons(43499)==0x4000 && cross.Buttons(43500)==0,
        "cross_diagnostic_uses_cross_only_and_same_bounded_deadline");
    cross.Key(&owner,cave::key::Shift,true,44000); cross.Key(&owner,'H',true,44010);
    cross.Key(&owner,'H',false,44012); cross.Key(&owner,cave::key::Shift,false,44013); cross.Acknowledge();
    check(cross.Buttons(74009)==0x4000 && cross.Buttons(74010)==0,
        "cross_diagnostic_long_hold_uses_same_deadline");
    cross.Key(&owner,'H',true,75000); cross.Focus(&owner,false); cross.Focus(&owner,true);
    check(cross.Buttons(75001)==0, "cross_diagnostic_clears_on_focus_loss");
    diagnostic.Key(&owner, 'V', true, 1200); diagnostic.Focus(&owner, false); diagnostic.Focus(&owner, true);
    check(diagnostic.Buttons(1201) == 0, "diagnostic_taps_cannot_survive_focus_loss");
    keyboard.Key(&owner, cave::key::Enter, true); keyboard.Key(&owner, cave::key::Enter, false);
    check(keyboard.Buttons() == 0, "released_short_keyboard_press_is_not_synthesized");
    keyboard.Acknowledge();
    check(keyboard.Buttons() == 0, "acknowledge_releases_completed_tap");
    keyboard.Key(&owner, 'Z', true); keyboard.Acknowledge(); keyboard.Key(&owner, 'Z', true);
    check(keyboard.Buttons() == 0x4000 && keyboard.pending == 0, "acknowledge_preserves_hold_without_repeat_edge");
    keyboard.Key(&owner, 'Z', false); keyboard.Key(&other, 'X', true); keyboard.Key(&other, 'X', false);
    keyboard.Key(&owner, cave::key::Enter, true); keyboard.Key(&owner, cave::key::Enter, false);
    keyboard.Focus(&owner, false); keyboard.Focus(&owner, true);
    check(keyboard.Buttons() == 0 && keyboard.pending == 0, "focus_loss_and_other_windows_cannot_replay_edges");
    keyboard.Focus(&owner, false); keyboard.Focus(&owner, true);
    kt::input::GamepadSnapshot input{}; input.buttons=0x104900;
    input.l2=31; input.left_x=0; input.left_y=0;
    PadData data; Translate(data, input);
    check(data.buttons == 0x104900 && data.left_x == 0 && data.left_y == 0 && data.l2 == 31 &&
          data.right_x==128 && data.right_y==128, "sdl_snapshot_to_ps4_report");
    History history;
    for (std::uint64_t i = 0; i < 80; ++i) { data.timestamp = i; history.Push(data); }
    std::array<PadData, 64> output{};
    check(history.Read(output.data(), 64) == 64 && output.front().timestamp == 16 && output.back().timestamp == 79 &&
          history.latest.timestamp == 79 && history.Read(output.data(), 2) == 0, "bounded_history_order_and_consumption");
    history.Push(data); data.timestamp = 90; history.Push(data);
    check(history.Read(output.data(), 1) == 1 && output[0].timestamp == 90 && history.Read(output.data(), 2) == 0,
          "single_poll_discards_old_history");
    check(ConfigureNativePadMouseLeft(L"triangle") && NativePadMouseLeftMapped() &&
          !ConfigureNativePadMouseLeft(L"not-a-button") && NativePadMouseLeftMapped() &&
          ConfigureNativePadMouseLeft(L"none") && !NativePadMouseLeftMapped() && ConfigureNativePadMouseLeft(L"triangle"),
          "mouse_configuration_validation_and_no_invalid_mutation");
    const auto custom = kt::input::ParseKeyboardConfig("[keyboard]\nsquare = Space, B\n");
    check(custom[cave::key::Space] == 0x8000 && custom['B'] == 0x8000 && !custom['C'] && custom['Z'] == 0x4000,
          "external_config_replaces_keys_and_retains_unlisted_defaults");
    Keyboard configured; configured.bindings = custom; configured.owner = &owner; configured.Focus(&owner, true);
    configured.Key(&owner, 'C', true); configured.Acknowledge();
    const bool old_key_removed = !configured.Buttons();
    configured.Key(&owner, cave::key::Space, true); configured.Key(&owner, 'B', true); configured.Acknowledge();
    configured.Key(&owner, cave::key::Space, false);
    const bool alias_held = configured.Buttons() == 0x8000;
    configured.Key(&owner, 'B', false);
    check(old_key_removed && alias_held && !configured.Buttons(), "configured_aliases_release_independently");
    configured.Key(&owner, 'B', true); configured.Focus(&owner, false); configured.Focus(&owner, true);
    check(!configured.Buttons() && !configured.pending, "configured_keys_clear_on_focus_loss");
    kt::input::KeyboardBindings cabinet{};
    cabinet['2']=8;cabinet[(cave::key::Numpad0 + 6)]=0x20;cabinet[cave::key::Numpad0]=0x4000;
    ConfigureNativePadSettings(custom,false,.2,cabinet);
    check(Initialize(nullptr) == 0 && Initialize(nullptr) == 0 && Read(0, nullptr, 0, false) == kHandle,
          "keyboard_backend_and_idempotence");
    auto& state = State();
    std::uint64_t before{};
    { std::lock_guard lock(state.mutex); before = state.ports[0].history.latest.timestamp; }
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    { std::lock_guard lock(state.mutex); check(state.ports[0].history.latest.timestamp > before, "real_background_sampling"); }
    using UserInitialize = int (KT_SYSV *)(const void*);
    const auto user_init = reinterpret_cast<UserInitialize>(ResolveUserImport("j3YMu1MVNNo", "libSceUserService", "libSceUserService"));
    const int user_ready = user_init(nullptr);
    const auto handle = Open(0x1000, 0, 0, nullptr, nullptr);
    ControllerInformation information{};
    check(user_ready == 0 && handle > 0 && Open(0x1000, 0, 0, nullptr, nullptr) == kOpened &&
          Read(handle, nullptr, 1, false) == kArgument && Read(handle, output.data(), 65, false) == kArgument &&
          Read(handle, output.data(), 1, true) == 0 && output[0].orientation[3] == 1 &&
          Information(handle, &information) == 0 && Close(handle) == 0 && Close(handle) == kHandle,
          "open_read_information_and_handle_lifetime");
    const auto edge_handle = Open(0x1000, 0, 0, nullptr, nullptr);
    NativePadAttachWindow(&owner); NativePadWindowFocus(&owner, true);
    check(Open(kNativeSecondUser,0,0,nullptr,nullptr)<0,"idle_second_device_is_not_a_second_signed_in_user");
    NativePadWindowKey(&owner,'2',true);
    const auto second_handle=Open(kNativeSecondUser,0,0,nullptr,nullptr);
    const std::array<unsigned,5> simultaneous{cave::key::Left,'Z',(cave::key::Numpad0 + 6),cave::key::Numpad0,'2'};
    for(const auto key:simultaneous)NativePadWindowKey(&owner,key,true);
    PadData first{},second{};
    check(second_handle>0 && second_handle!=edge_handle && Read(edge_handle,&first,1,true)==0 &&
          Read(second_handle,&second,1,true)==0 && first.buttons==0x4080 && second.buttons==0x4028,
          "two_keyboard_players_move_and_shoot_independently");
    NativePadWindowFocus(&owner,false);NativePadWindowFocus(&owner,true);
    check(Read(second_handle,&second,1,true)==0 && !second.buttons && Close(second_handle)==0 &&
          Read(edge_handle,&first,1,true)==0 && !first.buttons,"second_player_focus_loss_and_independent_close");
    check(!ConfigureNativePadMouseLeft(L"none") && NativePadMouseLeftMapped(), "late_mouse_reconfiguration_rejected");
    NativePadWindowKey(&owner, cave::key::Enter, true); NativePadWindowKey(&owner, cave::key::Enter, false);
    const auto invalid_read = Read(edge_handle, nullptr, 1, true);
    { std::lock_guard lock(state.mutex); check(invalid_read == kArgument && state.ports[0].keyboard.pending == 8,
        "invalid_report_does_not_consume_keyboard_edge"); }
    const auto edge_read = Read(edge_handle, output.data(), 1, true);
    { std::lock_guard lock(state.mutex); check(edge_read == 0 && !(output[0].buttons & 8) && !state.ports[0].keyboard.pending && !state.ports[0].keyboard.Buttons(),
        "single_report_returns_current_state_and_clears_dirty_notification"); }
    NativePadWindowKey(&owner, 'X', true); NativePadWindowKey(&owner, 'X', false);
    const auto multi_read = Read(edge_handle, output.data(), 64, false);
    { std::lock_guard lock(state.mutex); check(multi_read > 0 && !(output[multi_read - 1].buttons & 0x2000) && !state.ports[0].keyboard.pending,
        "multi_report_does_not_invent_a_sample_for_released_press"); }
    for (const int capacity : {2, 63}) {
        std::lock_guard lock(state.mutex);
        state.ports[0].keyboard.Focus(&owner, false); state.ports[0].keyboard.Focus(&owner, true);
        state.ports[0].history = {};
        PadData neutral{}; neutral.connected = 1;
        for (int i = 0; i < 64; ++i) { state.ports[0].history.Push(neutral); }
        state.ports[0].keyboard.Key(&owner, 'V', true); state.ports[0].keyboard.Key(&owner, 'V', false);
        const auto first_read = ReadReports(state, output.data(), capacity, false);
        bool all_neutral = first_read == capacity && !state.ports[0].keyboard.pending;
        for (int attempt=0;attempt<64;++attempt) {
            const auto number=ReadReports(state,output.data(),capacity,false);
            for(int i=0;i<number;++i) all_neutral &= !(output[i].buttons & 0x1000);
        }
        check(all_neutral, "bounded_history_never_synthesizes_a_missed_short_press");
    }
    {
        std::lock_guard lock(state.mutex);
        state.physical[0].device = 1;
        state.physical[0].buttons = 0x4000;
        state.physical[0].left_x = 32;
        state.Sample();
        ReadReports(state, output.data(), 1, true);
        state.physical[0].buttons = 0;
        state.physical[0].left_x = 128;
        const auto changed = ReadReports(state, output.data(), 63, false);
        check(changed == 1 && output[0].buttons == 0 && output[0].left_x == 128,
              "history_sees_release_and_stick_return_before_next_periodic_sample");
        check(ReadReports(state, output.data(), 63, false) == 0,
              "unchanged_history_read_does_not_create_reports");
        state.physical = {};
    }
    NativePadWindowKey(&owner, cave::key::MouseLeft, true);
    Read(edge_handle, output.data(), 1, true);
    const bool first_mouse_read = (output[0].buttons & 0x1000) != 0;
    Read(edge_handle, output.data(), 1, true);
    const bool held_mouse_read = (output[0].buttons & 0x1000) != 0;
    NativePadWindowKey(&owner, cave::key::MouseLeft, false);
    { std::lock_guard lock(state.mutex); state.Sample(); }
    Read(edge_handle, output.data(), 1, true);
    check(first_mouse_read && held_mouse_read && !(output[0].buttons & 0x1000), "physical_mouse_binding_in_real_pad_reports");
    NativePadWindowKey(&owner, cave::key::Space, true); NativePadWindowKey(&owner, 'B', true);
    Read(edge_handle, output.data(), 1, true);
    const bool configured_first = (output[0].buttons & 0x8000) != 0;
    NativePadWindowKey(&owner, cave::key::Space, false);
    { std::lock_guard lock(state.mutex); state.Sample(); }
    Read(edge_handle, output.data(), 1, true);
    const bool configured_still_held = (output[0].buttons & 0x8000) != 0;
    NativePadWindowKey(&owner, 'B', false); NativePadWindowKey(&owner, 'C', true);
    { std::lock_guard lock(state.mutex); state.Sample(); }
    Read(edge_handle, output.data(), 1, true);
    check(configured_first && configured_still_held && !(output[0].buttons & 0x8000), "configured_mapping_reaches_real_pad_reports");
    NativePadDetachWindow(&owner); NativePadAttachWindow(&owner); NativePadWindowFocus(&owner, true);
    NativePadWindowKey(&owner, cave::key::Space, true);
    Read(edge_handle, output.data(), 1, true);
    bool late_rejected = false;
    try { SetKeyboardBindings(kt::input::DefaultKeyboardBindings()); } catch (const std::runtime_error&) { late_rejected = true; }
    check(late_rejected && (output[0].buttons & 0x8000), "configured_mapping_survives_window_rebind_and_rejects_late_change");
    NativePadDetachWindow(&owner); Close(edge_handle);
    std::printf("{\"event\":\"pad_self_test\",\"passed\":%d,\"success\":%s}\n", passed, okay ? "true" : "false");
    return okay;
}

int PadDemo() {
    using UserInitialize = int (KT_SYSV *)(const void*);
    const auto user_init = reinterpret_cast<UserInitialize>(ResolveUserImport("j3YMu1MVNNo", "libSceUserService", "libSceUserService"));
    if (user_init(nullptr) != 0 || Initialize(nullptr) != 0) { return 1; }
    const auto handle = Open(0x1000, 0, 0, nullptr, nullptr);
    if (handle <= 0) { return 1; }
    std::atomic<int> result{-1};
    std::jthread window([&] { result.store(VideoDemo()); });
    std::uint32_t previous = ~0u; bool previous_focus = false;
    while (result.load() == -1) {
        PadData data;
        const auto status = Read(handle, &data, 1, true);
        if (status != 0) { UnsupportedApi("native_pad_demo_read", static_cast<unsigned>(status), nullptr); }
        bool focused{};
        { auto& state = State(); std::lock_guard lock(state.mutex); focused = state.ports[0].keyboard.focused; }
        if (data.buttons != previous || focused != previous_focus) {
            std::printf("{\"event\":\"native_pad_demo_input\",\"buttons\":%u,\"focused\":%s,\"timestamp_us\":%" PRIu64 "}\n",
                data.buttons, focused ? "true" : "false", data.timestamp);
            std::fflush(stdout); previous = data.buttons; previous_focus = focused;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    window.join();
    return Close(handle) == 0 ? result.load() : 1;
}
