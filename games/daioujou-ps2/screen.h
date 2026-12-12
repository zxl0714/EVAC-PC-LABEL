#pragma once
#include "gs_viewport.h"
#include "../../common/death_label_host.h"
#include <algorithm>

namespace cave::daioujou_ps2::screen {
inline ps2::GsPresentation Ps4Canvas(const DeathLabelScreen& screen) {
    const float width=screen.width/1920.0f, height=screen.height/1080.0f;
    const float left=0.5f+screen.offsetX/1920.0f-width/2;
    const float top=0.5f+screen.offsetY/1080.0f-height/2;
    return {16.0f/9.0f,left,top,width,height,screen.quarterTurns};
}

// SLPS-25233 draws the same arcade field into different parts of the TV signal.
// Coordinates are in GS scanout samples, before CRT aspect correction. The
// odd widths are NTSC active scanout widths at the game's GS clock dividers.
struct ArcadeField {
    unsigned x, width, height, turns;
};
constexpr ArcadeField Field(unsigned width, unsigned height) {
    if (height == 224) {
        // The 4:3 TATE signal carries 416 samples starting at x=17. The
        // cropped NTSC scanout drops 16 leading samples, the raw one keeps them.
        if (width == 448) return {17,416,224,1};
        if (width == 427) return {1,416,224,1};
        if (width == 640) return {113,416,224,1};
    }
    if (height == 448 && (width == 366 || width == 512))
        return {width == 366 ? 68u : 145u,224,448,0};
    return {};
}

// Fit the arcade image first. The two monitor modes have different amounts
// of blanking on either side; those samples must not move or shrink the game.
// Drawing the full scanout still displays the original map in the side margin.
inline ps2::GsViewport Standalone(ps2::GsViewport tv, unsigned width, unsigned height) {
    const auto field = Field(width,height);
    if (!field.width) return tv;
    const float aspect = field.turns ? 4.0f/3 : 3.0f/4;
    const float gameWidth = std::min(tv.width,tv.height * aspect);
    const float gameHeight = gameWidth / aspect;
    const float sampleWidth = gameWidth / field.width;
    return {tv.x + (tv.width-gameWidth)/2 - field.x*sampleWidth,
            tv.y + (tv.height-gameHeight)/2,width*sampleWidth,gameHeight,0};
}

// PS4 supplies the destination of just the arcade field, including the
// player's custom size/offset. Old save states may still supply a YOKO image.
inline ps2::GsViewport Hosted(ps2::GsViewport target, unsigned width, unsigned height) {
    const auto field = Field(width,height);
    if (!field.width) return target;
    const unsigned turns = (target.quarterTurns + 4 - field.turns) % 4;
    const float across = turns & 1u ? target.height : target.width;
    const float full = across * width / field.width;
    const unsigned margin = turns >= 2 ? width - field.x - field.width : field.x;
    const float offset = across * margin / field.width;
    if (turns & 1u)
        return {target.x,target.y-offset,target.width,full,turns};
    return {target.x-offset,target.y,full,target.height,turns};
}
}
