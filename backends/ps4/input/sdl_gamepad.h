#pragma once
#include <array>
#include <cstdint>
#include <memory>

namespace kt::input {
// Options, touchpad, shoulders and face buttons can start, confirm or insert a coin.
inline constexpr std::uint32_t kPrimarySelectionButtons = 0x8 | 0x100000 | 0xc00 | 0xf000;
struct GamepadSnapshot {
    std::uint32_t device{}, buttons{}, pending{};
    std::array<std::uint64_t, 32> edges{};
    std::uint8_t left_x=128, left_y=128, right_x=128, right_y=128, l2{}, r2{};
};
// Initialize/destroy on the host main thread. Poll under the pad mutex, on the
// sampler or at a game read. Buttons are current state; pending is only dirty
// notification and is never merged into the returned button/trigger state.
// SDL owns physical-device discovery only, never our window/keyboard/audio.
class SdlGamepad {
public:
    SdlGamepad();
    ~SdlGamepad();
    SdlGamepad(const SdlGamepad&) = delete;
    SdlGamepad& operator=(const SdlGamepad&) = delete;
    void Initialize();
    void Configure(bool enabled, double deadzone, bool swap_players=false, bool solo=false, unsigned shift=0);
    void SelectPrimaryOnFirstPress();
    void PrimaryKeyboardPressed();
    void Focus(bool focused);
    void ClearPending(unsigned player=0);
    bool HasPending(unsigned player=0);
    GamepadSnapshot Poll(unsigned player=0);
    std::array<GamepadSnapshot,2> PollAll();
    void Acknowledge(const GamepadSnapshot& delivered);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend bool SdlGamepadSelfTest();
    friend int SdlGamepadMonitor(unsigned seconds);
};
bool SdlGamepadSelfTest();
int SdlGamepadMonitor(unsigned seconds);
}
