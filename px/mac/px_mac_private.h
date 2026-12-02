// Shared internals of the Cocoa backend. Objective-C++ only; portable code sees px_window_t as an
// opaque forward declaration.

#pragma once

#include "px/px.h"
#include "px/px_internal.h"
#include <AppKit/AppKit.h>
#include <CoreVideo/CoreVideo.h>
#include <QuartzCore/QuartzCore.h>
#include <atomic>
#include <vector>

@class PXView;
@class PXWindowDelegate;
// Core Video produces ticks off the main thread. Only the main thread reads pxWindow.
@interface PXWindow : NSWindow {
@public
    std::atomic<bool> tickPending;
    std::atomic<double> animationTime;
}
@property(nonatomic, assign) px_window_t* pxWindow;
@end

enum class px_backing { metal, gl, software };

struct px_window_t {
    PXWindow* window = nil;
    __weak PXWindow* parent = nil;
    PXView* view = nil;
    PXWindowDelegate* delegate = nil;
    px_window_event_handler* handler = nullptr;

    CVDisplayLinkRef display_link = nullptr;
    bool closing = false;
    bool has_painted = false;
    px_backing backing = px_backing::metal;

    px_cursor_regions cursor_regions;
    bool cursor_locked = false;
    vec2 mouse_pos;
    bool mouse_inside = false;

    // Damage stays here until the GPU layer paints, including damage accumulated
    // while AppKit is resizing the view. Flush only notifies CA about new entries.
    std::vector<rect> dirty;
    size_t invalidated_count = 0;

    // Copied into each submitted drawable's completion block, so an in-flight notification never
    // dereferences a window that has since closed.
    base::copyable_function<void(uint64_t, double)> frame_presented_callback;
    uint64_t next_frame_id = 0;
    uint64_t current_frame_id = 0;
};

// Implemented in px_window.mm.
void px_mac_install_before_waiting_observer();
double px_mac_host_time_seconds(uint64_t ticks);
CGLContextObj px_mac_gl_context();
CALayer* px_mac_make_gl_layer(px_window_t* window);
CALayer* px_mac_make_metal_layer(px_window_t* window);

// Implemented in px_keycode.mm.
uint32_t px_mac_modifiers_from_ns(NSEventModifierFlags flags);
px_key px_mac_keycode_to_px_key(NSString* chars_ignoring_modifiers,
                                unsigned short key_code,
                                NSEventModifierFlags flags);
