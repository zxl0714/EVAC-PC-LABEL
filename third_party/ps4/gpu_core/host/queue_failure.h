#pragma once

#include "video_core/renderer_vulkan/vk_instance.h"
#include <cinttypes>
#include <cstdio>
#include <cstdlib>

namespace Ketsui::GpuCore {
// A failed submit will never signal the advertised tick. Don't drain the
// queue or run destructors that wait for it. Only terminate the game process.
[[noreturn]] inline void QueueFailure(const Vulkan::Instance& gpu, vk::Result result,
                                      const char* operation, std::uint64_t tick,
                                      unsigned batches, unsigned waits, unsigned signals) {
    std::fprintf(stderr,
        "{\"event\":\"gpu_queue_failure\",\"operation\":\"%s\",\"result\":%d,"
        "\"device_lost\":%s,\"vendor\":%u,\"device_id\":%u,\"driver_version\":%u,"
        "\"api_version\":%u,\"tick\":%" PRIu64 ",\"batches\":%u,\"waits\":%u,\"signals\":%u}\n",
        operation, static_cast<int>(result), result == vk::Result::eErrorDeviceLost ? "true" : "false",
        gpu.GetVendorID(), gpu.GetDeviceID(), gpu.GetDriverVersion(), gpu.ApiVersion(),
        tick, batches, waits, signals);
    std::fflush(stderr);
    std::_Exit(28);
}
} // namespace Ketsui::GpuCore
