/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2013 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <rex/chrono/clock.h>
#include <rex/input/intro_pacing.h>
#include <cmath>
#include <cstring>

#include <rex/dbg.h>
#include <rex/input/flags.h>
#ifdef __linux__
#include <rex/input/late_sample.h>
#include <rex/graphics/frame_timing.h>
#include <thread>
#endif
#include <rex/input/input_driver.h>
#include <rex/input/input_system.h>
#include <rex/input/guest_input_frame.h>
#include <rex/input/gamepad_mapping.h>
#include <rex/input/mnk/mnk_input_driver.h>
#include <rex/input/nop/nop_input_driver.h>
#include <rex/input/sdl/sdl_input_driver.h>
#include <rex/input/xinput/xinput_input_driver.h>
#include <rex/logging.h>

REXCVAR_DEFINE_STRING(input_backend, "sdl", "Input", "Input backend: sdl, xinput")
    .allowed({"sdl", "xinput"})
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_BOOL(guide_button, false, "Input", "Enable guide button pass-through");
REXCVAR_DEFINE_INT32(intro_vblanks, 0, "Input", "Initial title logo VBlank budget")
    .range(0, 600).lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace rex::input {

namespace {
std::atomic<uint64_t> guest_input_frame{};
std::atomic<bool> intro_polled{}, intro_input{}, intro_done{};
IntroPacing intro;
std::atomic<uint64_t> guest_vblank_deadline{};
uint32_t RoutedUser(uint32_t user, uint32_t primary) {
  return user == 0 ? primary : user == primary ? 0 : user;
}
}
uint64_t GuestInputFrame() { return guest_input_frame.load(std::memory_order_relaxed); }
void AdvanceGuestInputFrame() {
  const auto frame = guest_input_frame.fetch_add(1, std::memory_order_relaxed) + 1;
  if (intro_done.load(std::memory_order_relaxed)) return;
  using Clock = rex::chrono::Clock;
  using namespace std::chrono;
  const auto now = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
  const auto rate = Clock::guest_time_scalar();
  const auto change = intro.Advance(frame, now, REXCVAR_GET(intro_vblanks),
                                    intro_polled.load(), intro_input.load(), rate);
  if (intro.done()) intro_done.store(true);
  if (change == IntroPacing::Change::Start) {
    Clock::set_guest_time_scalar(IntroPacing::speed);
    REXLOG_INFO("INTRO_PACING start frame={} speed={}", frame, Clock::guest_time_scalar());
  } else if (change == IntroPacing::Change::Restore && rate == IntroPacing::speed) {
    Clock::set_guest_time_scalar(1.0);
    REXLOG_INFO("INTRO_PACING restored frame={} input={}", frame, intro_input.load());
  }
}
uint64_t GuestVblankDeadlineMicros() { return guest_vblank_deadline.load(std::memory_order_acquire); }
void PublishGuestVblankDeadlineMicros(uint64_t deadline) {
  guest_vblank_deadline.store(deadline, std::memory_order_release);
}

#ifdef __linux__
namespace {
std::atomic<bool> late_enabled{};
std::atomic<uint64_t> swap_end{};
std::atomic<uint64_t> sampled_frame{UINT64_MAX};
void DelayFirstPoll() {
  const auto frame = GuestInputFrame();
  if (sampled_frame.exchange(frame, std::memory_order_relaxed) == frame) return;
  thread_local LateSampleBudget budget;
  const auto now = graphics::FrameTiming::NowMicros();
  const auto deadline = GuestVblankDeadlineMicros();
  const auto delay = budget.Begin(frame, now, deadline, swap_end.load(std::memory_order_acquire));
  if (delay && GuestInputFrame() == frame && GuestVblankDeadlineMicros() == deadline) {
    std::this_thread::sleep_until(std::chrono::steady_clock::time_point(
        std::chrono::microseconds(now + delay)));
  }
  budget.Sampled(graphics::FrameTiming::NowMicros());
}
}
void EnableLateSampling(bool enabled) {
  late_enabled.store(enabled, std::memory_order_release);
}
void ObserveGuestSwap(uint64_t end_us) {
  if (late_enabled.load(std::memory_order_relaxed))
    swap_end.store(end_us, std::memory_order_release);
}
#endif

InputSystem::InputSystem(rex::ui::Window* window) : window_(window) {}

InputSystem::~InputSystem() = default;

X_STATUS InputSystem::Setup() {
  return X_STATUS_SUCCESS;
}

void InputSystem::Shutdown() {
  drivers_.clear();
}

void InputSystem::AddDriver(std::unique_ptr<InputDriver> driver) {
  drivers_.push_back(std::move(driver));
}

void InputSystem::AttachWindow(rex::ui::Window* window) {
  window_ = window;
  for (auto& driver : drivers_) {
    driver->OnWindowAvailable(window);
  }
}

void InputSystem::SetActiveCallback(std::function<bool()> callback) {
  for (auto& driver : drivers_) {
    driver->set_is_active_callback(callback);
  }
}

bool InputSystem::SelectPrimaryController(uint32_t user_index) {
  if (user_index >= merged_states_.size()) return false;
  std::lock_guard lock(state_mutex_);
  const auto selected = RoutedUser(user_index, primary_controller_);
  if (selected == primary_controller_) return true;
  merged_states_[0].connected = false;
  merged_states_[primary_controller_].connected = false;
  merged_states_[selected].connected = false;
  REXLOG_INFO("Input: controller slot {} claims local profile; physical {} -> {}",
              user_index, primary_controller_, selected);
  primary_controller_ = selected;
  return true;
}

void InputSystem::SelectPrimaryOnFirstStart() {
  std::lock_guard lock(state_mutex_);
  select_on_start_ = true;
}

X_RESULT InputSystem::GetCapabilities(uint32_t user_index, uint32_t flags,
                                      X_INPUT_CAPABILITIES* out_caps) {
  SCOPE_profile_cpu_f("hid");

  std::lock_guard state_lock(state_mutex_);
  bool any_connected = false;
  for (auto& driver : drivers_) {
    const auto source = RoutedUser(user_index, driver->IsKeyboardEmulation() ? primary_keyboard_ : primary_controller_);
    X_RESULT result = driver->GetCapabilities(source, flags, out_caps);
    if (result != X_ERROR_DEVICE_NOT_CONNECTED) {
      any_connected = true;
    }
    if (result == X_ERROR_SUCCESS) {
      return result;
    }
  }
  return any_connected ? X_ERROR_EMPTY : X_ERROR_DEVICE_NOT_CONNECTED;
}

X_RESULT InputSystem::GetState(uint32_t user_index, X_INPUT_STATE* out_state) {
  SCOPE_profile_cpu_f("hid");

  if (user_index >= merged_states_.size()) {
    return X_ERROR_BAD_ARGUMENTS;
  }
#ifdef __linux__
  // Never sleep with the driver state lock held.
  if (user_index == 0 && late_enabled.load(std::memory_order_acquire)) DelayFirstPoll();
#endif
  // Serialize polling and publication. Each guest controller has one packet
  // sequence for its visible merged state, not the max of unrelated devices.
  std::lock_guard state_lock(state_mutex_);
  auto& previous = merged_states_[user_index];

  bool any_connected = false;
  bool first_result = true;
  X_INPUT_STATE merged = {};

  for (auto& driver : drivers_) {
    X_INPUT_STATE state = {};
    const bool keyboard = driver->IsKeyboardEmulation();
    auto& primary = keyboard ? primary_keyboard_ : primary_controller_;
    const auto read = [&] {
      state = {};
      const auto result = driver->GetState(RoutedUser(user_index, primary), &state);
      if (result == X_ERROR_SUCCESS && !keyboard) RemapPhysicalGamepad(state.gamepad);
      return result;
    };
    X_RESULT result = read();
    if (select_on_start_ && result == X_ERROR_SUCCESS && (state.gamepad.buttons & X_INPUT_GAMEPAD_START)) {
      select_on_start_ = false;
      if (user_index != 0) {
        primary = RoutedUser(user_index, primary);
        primary_start_pending_ = true;
        merged_states_[0].connected = previous.connected = false;
        REXLOG_INFO("Input: first Start on {} slot {} claims local profile", keyboard ? "keyboard" : "controller", user_index);
        // The guest may poll this slot before or after slot zero in the same
        // frame. Only the local profile may observe the selecting press.
        result = read();
      }
    }
    if (result != X_ERROR_DEVICE_NOT_CONNECTED) {
      any_connected = true;
    }
    if (result == X_ERROR_SUCCESS) {
      if (first_result) {
        merged = state;
        first_result = false;
      } else {
        // Merge: OR buttons, max triggers, max-magnitude sticks
        merged.gamepad.buttons = static_cast<uint16_t>(merged.gamepad.buttons) |
                                 static_cast<uint16_t>(state.gamepad.buttons);
        merged.gamepad.left_trigger =
            std::max(merged.gamepad.left_trigger, state.gamepad.left_trigger);
        merged.gamepad.right_trigger =
            std::max(merged.gamepad.right_trigger, state.gamepad.right_trigger);

        auto merge_axis = [](int16_t a, int16_t b) -> int16_t {
          return (std::abs(static_cast<int>(a)) >= std::abs(static_cast<int>(b))) ? a : b;
        };
        merged.gamepad.thumb_lx = merge_axis(merged.gamepad.thumb_lx, state.gamepad.thumb_lx);
        merged.gamepad.thumb_ly = merge_axis(merged.gamepad.thumb_ly, state.gamepad.thumb_ly);
        merged.gamepad.thumb_rx = merge_axis(merged.gamepad.thumb_rx, state.gamepad.thumb_rx);
        merged.gamepad.thumb_ry = merge_axis(merged.gamepad.thumb_ry, state.gamepad.thumb_ry);

      }
    }
  }

  if (first_result) {
    previous.connected = false;
    return any_connected ? X_ERROR_EMPTY : X_ERROR_DEVICE_NOT_CONNECTED;
  }

  if (user_index == 0 && primary_start_pending_ && out_state) {
    merged.gamepad.buttons = static_cast<uint16_t>(merged.gamepad.buttons) | X_INPUT_GAMEPAD_START;
    primary_start_pending_ = false;
  }
  if (!previous.connected ||
      std::memcmp(&previous.gamepad, &merged.gamepad, sizeof(merged.gamepad)) != 0) {
    ++previous.packet;
    previous.gamepad = merged.gamepad;
    previous.connected = true;
  }
  merged.packet_number = previous.packet;
  if (!intro_done.load(std::memory_order_relaxed)) {
    const auto& pad = merged.gamepad;
    if (pad.buttons || pad.left_trigger || pad.right_trigger || pad.thumb_lx ||
        pad.thumb_ly || pad.thumb_rx || pad.thumb_ry)
      intro_input.store(true);
    if (!user_index) intro_polled.store(true);
  }

  if (out_state) {
    *out_state = merged;
  }
  return X_ERROR_SUCCESS;
}

X_RESULT InputSystem::SetState(uint32_t user_index, X_INPUT_VIBRATION* vibration) {
  SCOPE_profile_cpu_f("hid");

  std::lock_guard state_lock(state_mutex_);
  bool any_connected = false;
  for (auto& driver : drivers_) {
    const auto source = RoutedUser(user_index, driver->IsKeyboardEmulation() ? primary_keyboard_ : primary_controller_);
    X_RESULT result = driver->SetState(source, vibration);
    if (result != X_ERROR_DEVICE_NOT_CONNECTED) {
      any_connected = true;
    }
    if (result == X_ERROR_SUCCESS) {
      return result;
    }
  }
  return any_connected ? X_ERROR_EMPTY : X_ERROR_DEVICE_NOT_CONNECTED;
}

X_RESULT InputSystem::GetKeystroke(uint32_t user_index, uint32_t flags,
                                   X_INPUT_KEYSTROKE* out_keystroke) {
  SCOPE_profile_cpu_f("hid");

  std::lock_guard state_lock(state_mutex_);
  bool any_connected = false;
  for (auto& driver : drivers_) {
    const auto primary = driver->IsKeyboardEmulation() ? primary_keyboard_ : primary_controller_;
    const auto source = RoutedUser(user_index, primary);
    X_RESULT result = driver->GetKeystroke(source, flags, out_keystroke);
    if (result != X_ERROR_DEVICE_NOT_CONNECTED) {
      any_connected = true;
    }
    // An idle device must not hide a keystroke from another connected driver.
    if (result == X_ERROR_SUCCESS) {
      if (!intro_done.load(std::memory_order_relaxed)) intro_input.store(true);
      if (out_keystroke)
        out_keystroke->user_index = static_cast<uint8_t>(RoutedUser(out_keystroke->user_index, primary));
      return result;
    }
  }
  return any_connected ? X_ERROR_EMPTY : X_ERROR_DEVICE_NOT_CONNECTED;
}

std::unique_ptr<InputSystem> CreateDefaultInputSystem(bool tool_mode) {
  auto input = std::make_unique<InputSystem>(nullptr);

  if (!tool_mode) {
#if REX_PLATFORM_WIN32
    if (REXCVAR_GET(input_backend) == "xinput") {
      auto xinput_driver = std::make_unique<xinput::XinputInputDriver>(nullptr, 0);
      if (xinput_driver->Setup() == X_STATUS_SUCCESS) {
        input->AddDriver(std::move(xinput_driver));
      }
    }
#endif

    if (REXCVAR_GET(input_backend) == "sdl") {
      auto sdl_driver = std::make_unique<sdl::SDLInputDriver>(nullptr, 0);
      if (sdl_driver->Setup() == X_STATUS_SUCCESS) {
        input->AddDriver(std::move(sdl_driver));
      }
    }

    // MnK driver (keyboard/mouse -> controller emulation)
    auto mnk_driver = std::make_unique<mnk::MnkInputDriver>(nullptr, 0);
    if (mnk_driver->Setup() == X_STATUS_SUCCESS) {
      input->AddDriver(std::move(mnk_driver));
    }
  }

  // NOP driver (primary in tool mode, fallback otherwise)
  uint8_t nop_index = tool_mode ? 0 : 1;
  input->AddDriver(std::make_unique<nop::NopInputDriver>(nullptr, nop_index));
  return input;
}

}  // namespace rex::input
