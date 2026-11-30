#include "native_diagnostics.h"
#include "native_host_timing.h"
#include "native_memory.h"
#include "native_profile.h"
#include "native_resident_gpu.h"
#include <SDL3/SDL.h>
#include "native_video.h"
#include "video/sdl_window.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

void SetNativeErrno(int) {}
void TraceNativeApi(const char*, std::uint64_t, const void*) {}
[[noreturn]] void UnsupportedApi(const char* name, std::uint64_t detail, const void*) {
    std::fprintf(stderr, "Unexpected video call %s (%lu)\n", name, detail);
    std::abort();
}
bool EmitNativeHostOperation(const char*, const char*, std::uint64_t, const void*,
                             std::uint64_t, std::uint64_t, std::uint64_t) noexcept { return true; }

template<class Function>
Function Video(const char* nid) {
    return reinterpret_cast<Function>(ResolveVideoImport(nid, "libSceVideoOut", "libSceVideoOut"));
}
int CheckDeathLabelWindow() {
    const auto open = Video<int(*)(int, int, int, const void*)>("Up36PTk687E");
    const auto close = Video<int(*)(int)>("uquVH4-Du78");
    const int handle = open(0xff, 0, 0, nullptr);
    if (handle <= 0) return 1;
    SDL_WindowID original{};
    cave::DeathLabelHost host;
    host.padContext = &original;
    auto borrow = [](const cave::DeathLabelHost* request) noexcept {
        auto& previous = *static_cast<SDL_WindowID*>(request->padContext);
        const auto current = SDL_GetWindowID(static_cast<SDL_Window*>(request->window));
        if (!current || (previous && previous != current) || !request->closeEvent ||
            !request->readPad || !request->readKeys) return cave::DeathLabelResult::Failed;
        previous = current;
        return cave::DeathLabelResult::Exit;
    };
    for (int visit = 0; visit < 2; ++visit)
        if (RunNativeVideoDeathLabel(host, borrow) != cave::DeathLabelResult::Exit) return 2;
    return close(handle) == 0 ? 0 : 3;
}

int main(int argc, char** argv) {
    NativeDisplaySettings settings;
    settings.window_width = 640;
    settings.window_height = 360;
    ConfigureNativeDisplay(settings);
    NativeVideoSession video;
    if (argc == 2) {
        NativeResidentGpu gpu(argv[1], false);
        return video.Run(CheckDeathLabelWindow);
    }
    return video.Run([] {
        const auto open = Video<int(*)(int, int, int, const void*)>("Up36PTk687E");
        const auto close = Video<int(*)(int)>("uquVH4-Du78");
        const auto register_buffers = Video<int(*)(int, int, void* const*, int, const kt::gfx::DisplayAttribute*)>("w3BY+tAEiQY");
        const auto unregister = Video<int(*)(int, int)>("N5KDtkIjjJ4");
        using Allocate = int(*)(std::int64_t, std::int64_t, std::uint64_t, std::uint64_t, int, std::int64_t*);
        using Map = int(*)(void**, std::uint64_t, int, int, std::int64_t, std::uint64_t);
        const auto allocate = reinterpret_cast<Allocate>(ResolveMemoryImport("rTXw65xmLIA"));
        const auto map = reinterpret_cast<Map>(ResolveMemoryImport("L-Q3LEjIbgA"));
        const auto release = reinterpret_cast<int(*)(std::uint64_t, std::uint64_t)>(ResolveMemoryImport("MBuItvba6z8"));
        const int handle = open(0xff, 0, 0, nullptr);
        if (handle <= 0 || open(0xff, 0, 0, nullptr) >= 0) return 1;
        std::int64_t physical{};
        void* pixels{};
        constexpr std::uint64_t bytes = 0x20000;
        if (allocate(0, kNativeProfile.direct_bytes, bytes, 0x200000, 3, &physical) ||
            map(&pixels, bytes, 0x33, 0, physical, 0x200000)) return 2;
        const kt::gfx::DisplayAttribute layout{0x80000000u, 1, 0, 128, 64, 128, 0, 0, 0};
        std::memset(pixels, 0x7f, 128 * 64 * 4);
        const auto group = register_buffers(handle, 0, &pixels, 1, &layout);
        if (group < 0) return 3;
        NativeVideoPresentTiming timing;
        if (PresentNativeVideoGpu(handle, 0, 1, 123, &timing) != NativeVideoResult::Completed || !timing.completed) return 4;
        if (unregister(handle, group) || release(physical, bytes) || close(handle)) return 5;
        const int second = open(0xff, 0, 0, nullptr);
        return second > handle && close(second) == 0 ? 0 : 6;
    });
}
