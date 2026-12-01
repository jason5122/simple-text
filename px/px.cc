#include "px/px.h"

#include "px/px_internal.h"
#include <deque>
#include <utility>

namespace {

px_application_event_handler* g_app_handler = nullptr;

std::deque<base::function<void() &&>>& post_event_callbacks() {
    static std::deque<base::function<void() &&>> callbacks;
    return callbacks;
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
