/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2021 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <cstdlib>
#include <SDL3/SDL_video.h>

#include <rex/ui/surface_gnulinux.h>

namespace rex {
namespace ui {

bool WaylandWindowSurface::GetSizeImpl(uint32_t& width, uint32_t& height) const {
  int w = 0, h = 0;
  if (!SDL_GetWindowSizeInPixels(window_, &w, &h) || w <= 0 || h <= 0) return false;
  width = uint32_t(w);
  height = uint32_t(h);
  return true;
}

bool XcbWindowSurface::GetSizeImpl(uint32_t& width_out, uint32_t& height_out) const {
  xcb_get_geometry_reply_t* reply =
      xcb_get_geometry_reply(connection_, xcb_get_geometry(connection_, window_), nullptr);
  if (!reply) {
    return false;
  }
  width_out = reply->width;
  height_out = reply->height;
  std::free(reply);
  return true;
}

}  // namespace ui
}  // namespace rex
