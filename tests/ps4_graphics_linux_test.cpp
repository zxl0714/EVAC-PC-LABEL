#include "graphics/pm4.h"
#include "graphics/shader_compiler.h"
#include "graphics/vulkan_device.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string_view>

int main(int argc, char** argv) {
    using namespace kt::gfx;
    try {
        if (argc == 1) return DisplayLayoutSelfTest() && pm4::SelfTest() && ShaderSelfTest() ? 0 : 1;
        if (argc != 2 || std::string_view(argv[1]) != "--device") return 2;
        if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
        struct Quit { ~Quit() { SDL_Quit(); } } quit;
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
            SDL_CreateWindow("EVAC PS4 graphics test", 640, 360, SDL_WINDOW_VULKAN), SDL_DestroyWindow);
        if (!window) throw std::runtime_error(SDL_GetError());
        VulkanDevice device(window.get());
        if (!RasterSelfTest(device) || !AttachmentSelfTest(device)) return 1;
        const auto layout = DescribeDisplay({0x80000000u, 1, 0, 1280, 720, 1280, 0, 0, 0}, false);
        if (layout.error != LayoutError::None) return 1;
        const auto image = device.CreateDisplayImage(layout.layout);
        std::vector<std::uint8_t> pixels(1280 * 720 * 4, 0x80);
        const auto presented = device.Present(image, pixels);
        device.WaitIdle();
        device.DestroyDisplayImage(image);
        return presented == PresentStatus::Completed ? 0 : 1;
    } catch (const std::exception& error) { std::fprintf(stderr, "%s\n", error.what()); return 1; }
}
