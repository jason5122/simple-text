#include "px/px.h"

#include "px/px_internal.h"
#include <algorithm>
#include <deque>
#include <utility>

namespace {

px_application_event_handler* g_app_handler = nullptr;

std::deque<base::function<void() &&>>& post_event_callbacks() {
    static std::deque<base::function<void() &&>> callbacks;
    return callbacks;
}

rect intersect_rect(rect a, rect b) {
    const double left = std::max(a.x, b.x);
    const double top = std::max(a.y, b.y);
    const double right = std::min(a.right(), b.right());
    const double bottom = std::min(a.bottom(), b.bottom());
    return rect{left, top, std::max(0.0, right - left), std::max(0.0, bottom - top)};
}

rect union_rect(rect a, rect b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const double left = std::min(a.x, b.x);
    const double top = std::min(a.y, b.y);
    const double right = std::max(a.right(), b.right());
    const double bottom = std::max(a.bottom(), b.bottom());
    return rect{left, top, right - left, bottom - top};
}

}  // namespace

void px_set_application_event_handler(px_application_event_handler* handler) {
    g_app_handler = handler;
}

px_application_event_handler& px_application_handler() {
    static px_application_event_handler default_handler;
    return g_app_handler ? *g_app_handler : default_handler;
}

bool px_set_event_text(px_event_t* event, const char* utf8, size_t length) {
    constexpr size_t kCapacity = sizeof(px_event_t::text) - 1;  // reserve the terminator

    size_t n = length < kCapacity ? length : kCapacity;
    if (n < length) {
        // Back off over any continuation bytes (10xxxxxx) so the cut lands on a lead byte.
        while (n > 0 && (static_cast<unsigned char>(utf8[n]) & 0xC0) == 0x80) {
            --n;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        event->text[i] = utf8[i];
    }
    event->text[n] = '\0';
    return n == length;
}

void px_mark_dirty(px_window_t* window) {
    if (!window) {
        return;
    }
    const vec2 size = px_window_size(window);
    px_mark_rect_dirty(window, rect{0.0, 0.0, size.x, size.y});
}

void px_callback_after_event(base::function<void() &&>&& callback) {
    post_event_callbacks().push_back(std::move(callback));
}

void dispatch_post_event_callbacks() {
    auto& callbacks = post_event_callbacks();
    while (!callbacks.empty()) {
        auto callback = std::move(callbacks.front());
        callbacks.pop_front();
        std::move(callback)();
    }
}

rect px_normalize_dirty_rects(std::vector<rect>& dirty, rect window_bounds, bool exact_clip) {
    rect bounds;
    size_t count = 0;
    for (rect area : dirty) {
        area = intersect_rect(area, window_bounds);
        if (area.empty()) continue;
        dirty[count++] = area;
        bounds = union_rect(bounds, area);
    }
    dirty.resize(count);
    if (dirty.empty()) {
        bounds = window_bounds;
        dirty.push_back(bounds);
    } else if (count > 128 || (!exact_clip && count > 1)) {
        dirty.assign(1, bounds);
    }
    return bounds;
}

void px_cursor_regions::set(const px_tracking_rect_t* regions, int count) {
    if (regions && count > 0) rects.assign(regions, regions + count);
    else rects.clear();
}

px_cursor_t px_cursor_regions::cursor_at(vec2 point, px_window_event_handler& fallback) const {
    px_cursor_t cursor = PX_CURSOR_ARROW;
    bool matched = false;
    for (const auto& region : rects) {
        if (!region.area.contains(point)) continue;
        matched = true;
        if (region.cursor == PX_CURSOR_CROSSHAIR) return PX_CURSOR_CROSSHAIR;
        if (cursor >= PX_CURSOR_RESIZE_LEFT && region.cursor >= PX_CURSOR_RESIZE_LEFT) {
            cursor = static_cast<px_cursor_t>(cursor | region.cursor);
        } else {
            cursor = std::max(cursor, region.cursor);
        }
    }
    return matched ? cursor : fallback.calculate_cursor(point);
}
