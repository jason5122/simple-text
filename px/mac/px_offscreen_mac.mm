#include "px/px_offscreen.h"

#include "px/mac/px_offscreen_mac.h"
#include <cmath>
#include <cstdlib>
#include <limits>

px_offscreen_t* px_create_offscreen(double width, double height, double dpi_scale) {
    const double w = std::round(width * dpi_scale);
    const double h = std::round(height * dpi_scale);
    if (!(dpi_scale > 0 && w >= 1 && h >= 1 && w <= std::numeric_limits<int>::max() &&
          h <= std::numeric_limits<int>::max()))
        return nullptr;
    std::unique_ptr<px_offscreen_t> backend =
        std::getenv("PX_GL") != nullptr ? px_create_gl_offscreen(width, height, dpi_scale)
                                        : px_create_metal_offscreen(width, height, dpi_scale);
    return backend.release();
}

void px_destroy_offscreen(px_offscreen_t* surface) { delete surface; }

bool px_offscreen_paint(px_offscreen_t* surface, px_window_event_handler* handler) {
    return surface && handler && surface->paint(handler);
}

const uint32_t* px_offscreen_pixels(const px_offscreen_t* surface) {
    return surface ? surface->pixels() : nullptr;
}

int px_offscreen_width(const px_offscreen_t* surface) { return surface ? surface->width() : 0; }

int px_offscreen_height(const px_offscreen_t* surface) { return surface ? surface->height() : 0; }
