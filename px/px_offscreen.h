#pragma once

#include "px/px.h"
#include <cstdint>

// A windowless Metal or OpenGL render target. Paints use the window renderer and
// can be read back without running a window server event loop.
struct px_offscreen_t;

// `width` and `height` are logical, as in px_create_window; the surface holds width * dpi_scale by
// height * dpi_scale device pixels. Null when the platform has no offscreen path or no GPU.
px_offscreen_t* px_create_offscreen(double width, double height, double dpi_scale);
void px_destroy_offscreen(px_offscreen_t* surface);

// Paints the whole surface through `handler` and reads the result back, blocking until the GPU is
// done. False if the frame could not be recorded or completed, in which case the previously read
// pixels are left alone.
bool px_offscreen_paint(px_offscreen_t* surface, px_window_event_handler* handler);

// Tightly packed premultiplied BGRA device pixels from the most recent successful paint, first row
// at the top. Valid until the next paint or until the surface is destroyed; null before the first
// successful paint.
const uint32_t* px_offscreen_pixels(const px_offscreen_t* surface);
int px_offscreen_width(const px_offscreen_t* surface);
int px_offscreen_height(const px_offscreen_t* surface);
