#pragma once

#include "px/px.h"
#include <cstdint>
#include <vector>

class px_application_event_handler;

px_application_event_handler& px_application_handler();

// Called by the platform backend after event dispatch and before drawing.
void dispatch_post_event_callbacks();

// Clip pending damage to the window. A coarse clip or more than 128 rectangles
// requires painting the entire bounding rectangle, including the gaps.
rect px_normalize_dirty_rects(std::vector<rect>& dirty,
                              rect window_bounds,
                              bool exact_clip = true);

// Encoded in the glyph program's fragment uniforms on GL and Metal.
enum class px_text_render_type : uint32_t { normal, faded, clipped };

struct px_cursor_regions {
    std::vector<px_tracking_rect_t> rects;
    void set(const px_tracking_rect_t* regions, int count);
    px_cursor_t cursor_at(vec2 point, px_window_event_handler& fallback) const;
};
