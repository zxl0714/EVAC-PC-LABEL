#pragma once

namespace cave::ps2 {
struct GsPresentation {
    // Normalized destination inside an aspect-fitted canvas. A zero canvas
    // aspect uses the standalone game's monitor type.
    float canvasAspect{};
    float x{}, y{}, width{}, height{};
    unsigned quarterTurns{};
};
// Destination in physical pixels; rotation is clockwise from the sampled image.
struct GsViewport {
    float x, y, width, height;
    unsigned quarterTurns;
};
using ScanoutMapper = GsViewport (*)(GsViewport destination, unsigned sourceWidth, unsigned sourceHeight);
}
