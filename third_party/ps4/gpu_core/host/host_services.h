#pragma once

#include <cstdint>
#include <cstddef>
#include <filesystem>

namespace Ketsui::GpuCore {

struct HostSettings {
  bool validation_core = true;
  bool validation_sync = true;
  bool validation_gpu = false;
  bool hdr = false;
  bool neo = false;
  bool direct_memory_access = false;
  bool inline_fetch_shader = false;
  bool dump_shaders = false;
  bool host_markers = false;
  bool guest_markers = false;
  bool readback_linear_images = true;
  std::uint32_t readbacks_mode = 2;
  std::filesystem::path log_directory;
  void *native_window = nullptr;
  bool presentation_support = false;
#ifdef __linux__
  bool wayland = false;
  void (*set_cache_fault_handler)(bool (*)(void*, void*) noexcept) = nullptr;
#endif
  bool vsync = true;
  bool reflex = false;
  bool amd_anti_lag = false;
  bool diagnostic_shared_present_queue = false;
  bool (*diagnostic_sink)(const char*, std::size_t) noexcept = nullptr;
  std::filesystem::path pipeline_cache_directory;
};

void ConfigureHost(HostSettings settings);
#ifdef __linux__
void SetCacheSignalCallback(bool (*callback)(void*, void*) noexcept);
#endif
std::uint32_t ValidationErrors();
std::uint32_t OverlaySubmissions();
bool IsNeoMode();
bool HasPresentationSupport();
bool ReflexRequested();
bool AmdAntiLagRequested();
const std::filesystem::path& PipelineCacheDirectory();
void TimingLog(const char* format, ...) noexcept;

} // namespace Ketsui::GpuCore
