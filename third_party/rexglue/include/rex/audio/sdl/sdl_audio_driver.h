/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#pragma once

#include <mutex>
#include <queue>
#include <stack>
#include <atomic>
#include <thread>

#include <rex/audio/audio_driver.h>
#include <rex/thread.h>

#include <SDL3/SDL.h>

namespace rex::audio::sdl {

class SDLAudioDriver : public AudioDriver {
 public:
  SDLAudioDriver(memory::Memory* memory, rex::thread::Semaphore* semaphore);
  ~SDLAudioDriver() override;

  bool Initialize();
  void SubmitFrame(uint32_t frame_ptr) override;
  void Shutdown();

 protected:
  static void SDLCallback(void* userdata, SDL_AudioStream* stream, int additional_amount,
                          int total_amount);

  rex::thread::Semaphore* semaphore_ = nullptr;

  SDL_AudioStream* sdl_stream_ = nullptr;
  bool sdl_initialized_ = false;
  uint8_t sdl_device_channels_ = 0;

  static constexpr uint32_t frame_frequency_ = 48000;
  static constexpr uint32_t frame_channels_ = 6;
  static constexpr uint32_t channel_samples_ = 256;
  static constexpr uint32_t frame_samples_ = frame_channels_ * channel_samples_;
  static constexpr uint32_t frame_size_ = sizeof(float) * frame_samples_;
  struct QueuedFrame { float* data; uint64_t submitted_us; };
  std::queue<QueuedFrame> frames_queued_ = {};
  std::stack<float*> frames_unused_ = {};
  std::mutex frames_mutex_ = {};
  void DiagnosticThreadMain();
  std::atomic<bool> diagnostic_running_{false};
  std::thread diagnostic_thread_;
  std::atomic<uint64_t> submitted_{0}, consumed_{0}, silence_{0};
  std::atomic<uint64_t> last_submit_us_{0}, last_callback_us_{0};
  std::atomic<uint64_t> submit_gap_max_us_{0}, callback_gap_max_us_{0};
  std::atomic<uint64_t> callback_busy_max_us_{0}, frame_age_max_us_{0};
  std::atomic<uint64_t> queue_peak_{0};
  std::atomic<uint64_t> signal_blocks_{0};
  std::atomic<uint32_t> signal_peak_bits_{0};
};

}  // namespace rex::audio::sdl
