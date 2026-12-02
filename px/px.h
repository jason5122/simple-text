// Platform services use opaque window and font handles. Native events and paints
// arrive through the handler installed when a window is created.

#pragma once

#include "base/color.h"
#include "base/function.h"
#include "base/geometry.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#if defined(__APPLE__)
#include <Availability.h>
#endif

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// OPAQUE HANDLES
// ─────────────────────────────────────────────────────────────────────────────────────────────────
// Defined only inside the per-platform translation units. Portable code never sees the contents.
struct px_window_t;
struct px_font_t;
struct fx_layout;

class px_render_context;
class px_window_event_handler;
class px_application_event_handler;
class px_input_client;

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// GEOMETRY
// ─────────────────────────────────────────────────────────────────────────────────────────────────
// px interprets logical geometry with a top-left origin and y growing downward. The Cocoa backend
// flips its native coordinates; -[PXView isFlipped] returns YES in ST for the same reason.
struct px_font_metrics {
    float ascent = 0.0f;
    float descent = 0.0f;
    float leading = 0.0f;
    float line_height = 0.0f;
    float raster_ascent = 0.0f;
};

// ST's fill_mode also represents textured/repeating fills. Solid color is the first useful slice
// of that type and is the only one implemented until px_texture is reconstructed.
struct fill_mode {
    ::color color;

    fill_mode() = default;
    explicit fill_mode(::color value) : color(value) {}
};

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// KEYS
// ─────────────────────────────────────────────────────────────────────────────────────────────────
// A px_key is either a Unicode codepoint, or PX_KEY_NAMED | code for keys that have no character.
// ST uses exactly this encoding, with Win32 virtual-key numbering as the canonical code space --
// the Mac backend translates *to* VK values rather than the other way around. Observed in the
// binary: 0x8000000D is Return, and 0x8000010F is keypad Enter, chosen when lParam bit 24 (the
// extended-key flag) is set.
using px_key = uint32_t;

inline constexpr px_key PX_KEY_NAMED = 0x80000000u;

enum : px_key {
    PX_KEY_NONE = 0,

    PX_KEY_BACKSPACE = PX_KEY_NAMED | 0x08,
    PX_KEY_TAB = PX_KEY_NAMED | 0x09,
    PX_KEY_ENTER = PX_KEY_NAMED | 0x0D,
    PX_KEY_PAUSE = PX_KEY_NAMED | 0x13,
    PX_KEY_ESCAPE = PX_KEY_NAMED | 0x1B,
    PX_KEY_SPACE = PX_KEY_NAMED | 0x20,
    PX_KEY_PAGE_UP = PX_KEY_NAMED | 0x21,
    PX_KEY_PAGE_DOWN = PX_KEY_NAMED | 0x22,
    PX_KEY_END = PX_KEY_NAMED | 0x23,
    PX_KEY_HOME = PX_KEY_NAMED | 0x24,
    PX_KEY_LEFT = PX_KEY_NAMED | 0x25,
    PX_KEY_UP = PX_KEY_NAMED | 0x26,
    PX_KEY_RIGHT = PX_KEY_NAMED | 0x27,
    PX_KEY_DOWN = PX_KEY_NAMED | 0x28,
    PX_KEY_INSERT = PX_KEY_NAMED | 0x2D,
    PX_KEY_DELETE = PX_KEY_NAMED | 0x2E,

    PX_KEY_F1 = PX_KEY_NAMED | 0x70,
    PX_KEY_F2 = PX_KEY_NAMED | 0x71,
    PX_KEY_F3 = PX_KEY_NAMED | 0x72,
    PX_KEY_F4 = PX_KEY_NAMED | 0x73,
    PX_KEY_F5 = PX_KEY_NAMED | 0x74,
    PX_KEY_F6 = PX_KEY_NAMED | 0x75,
    PX_KEY_F7 = PX_KEY_NAMED | 0x76,
    PX_KEY_F8 = PX_KEY_NAMED | 0x77,
    PX_KEY_F9 = PX_KEY_NAMED | 0x78,
    PX_KEY_F10 = PX_KEY_NAMED | 0x79,
    PX_KEY_F11 = PX_KEY_NAMED | 0x7A,
    PX_KEY_F12 = PX_KEY_NAMED | 0x7B,

    // Beyond the VK space: synthetic keys ST invents for positions Win32 folds together.
    PX_KEY_KEYPAD_ENTER = PX_KEY_NAMED | 0x10F,
};

// Cocoa maps shift, control, option, and command to bits 5 through 8.
enum : uint32_t {
    PX_MOD_SHIFT = 1u << 5,
    PX_MOD_CONTROL = 1u << 6,
    PX_MOD_ALT = 1u << 7,         // Option on macOS
    PX_MOD_SUPER = 1u << 8,       // Command on macOS
    PX_MOD_CAPS_LOCK = 1u << 10,  // px extension
};

enum px_mouse_button : int {
    PX_MOUSE_NONE = 0,
    PX_MOUSE_LEFT = 1,
    PX_MOUSE_RIGHT = 2,
    PX_MOUSE_MIDDLE = 3,
    PX_MOUSE_X1 = 4,
    PX_MOUSE_X2 = 5,
};

enum px_cursor_t : int {
    PX_CURSOR_ARROW = 0,
    PX_CURSOR_IBEAM = 1,
    PX_CURSOR_INVERSE_IBEAM = 2,
    PX_CURSOR_POINTING_HAND = 3,
    PX_CURSOR_OPEN_HAND = 4,
    PX_CURSOR_RESIZE_LEFT = 8,
    PX_CURSOR_RESIZE_RIGHT = 16,
    PX_CURSOR_RESIZE_LEFT_RIGHT = 0x18,
    PX_CURSOR_RESIZE_UP = 32,
    PX_CURSOR_RESIZE_DOWN = 64,
    PX_CURSOR_RESIZE_UP_DOWN = 0x60,
    PX_CURSOR_CROSSHAIR = 0x100,  // Local extension. Build 4212 uses 2 for its inverse I-beam.
};

struct px_tracking_rect_t {
    rect area;
    px_cursor_t cursor;
};

enum class px_scroll_phase { none, began, stationary, changed, ended, cancelled };

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// EVENTS
// ─────────────────────────────────────────────────────────────────────────────────────────────────
// One tag space for every platform. The numbering is ST's, recovered from its Win32 WndProc jump
// tables and cross-checked against the Cocoa entry points.
enum px_event_type : int {
    // 0 is the value a memset leaves behind, and it is what ST's key path relies on: the
    // WM_KEYDOWN
    // arm never stores a tag at all.
    PX_EVENT_KEY = 0,
    PX_EVENT_CHARACTER = 1,          // WM_CHAR
    PX_EVENT_MOUSE_BUTTON = 2,       // WM_*BUTTONDOWN / UP / DBLCLK
    PX_EVENT_MOUSE_MOTION = 3,       // WM_MOUSEMOVE
    PX_EVENT_MOUSE_LEAVE = 4,        // WM_MOUSELEAVE
    PX_EVENT_SCROLL = 6,             // WM_HSCROLL / WM_VSCROLL
    PX_EVENT_CAPTURE_LOST = 7,       // WM_CAPTURECHANGED
    PX_EVENT_RESIZE = 8,             // WM_SIZE, -[PXWindowDelegate windowDidResize:]
    PX_EVENT_DESTROY = 9,            // WM_DESTROY
    PX_EVENT_DPI_CHANGED = 10,       // WM_DPICHANGED
    PX_EVENT_DROP_FILES = 11,        // WM_DROPFILES
    PX_EVENT_FOCUS_GAINED = 13,      // WM_SETFOCUS
    PX_EVENT_FOCUS_LOST = 14,        // WM_KILLFOCUS
    PX_EVENT_SETTINGS_CHANGED = 21,  // WM_SETTINGCHANGE
};

// Value-initialize before dispatch. The tag identifies which fields apply.
struct px_event_t {
    px_event_type type = PX_EVENT_KEY;
    px_window_t* window = nullptr;

    // When the event happened, on the px_now() clock. Input events carry the platform's own
    // timestamp (the HID time on macOS), which is what a scroll predictor should use; the time the
    // main thread got around to the event is jittered by whatever it was doing. Zero is never
    // sent: the funnel fills in px_now() for events with no native time.
    double timestamp = 0.0;

    // PX_EVENT_KEY / PX_EVENT_CHARACTER / all mouse events.
    uint32_t modifiers = 0;

    // PX_EVENT_KEY.
    px_key key = PX_KEY_NONE;
    bool pressed = false;
    bool repeat = false;

    // PX_EVENT_CHARACTER. UTF-8, NUL-terminated. Sized to hold a composed sequence comfortably;
    // ST's oversized event struct exists for the same reason.
    char text[64] = {};

    // Mouse events, in window-space points with a top-left origin.
    vec2 pos;
    px_mouse_button button = PX_MOUSE_NONE;
    int click_count = 0;

    // PX_EVENT_SCROLL. Positive dy scrolls the content up (finger moves up).
    vec2 scroll_delta;
    bool precise_scroll = false;
    // Positive x/y requests scrolling right/down. Wheels report steps and precise
    // devices report logical points. scroll_delta above retains the editor's convention.
    vec2 wheel_delta;
    vec2 precise_delta;
    px_scroll_phase scroll_phase = px_scroll_phase::none;

    // PX_EVENT_RESIZE / PX_EVENT_DPI_CHANGED.
    vec2 size;
    double dpi_scale_factor = 1.0;

    // PX_EVENT_DROP_FILES. Points at storage owned by the platform layer, valid only for the
    // duration of the handle_event call.
    const char* const* paths = nullptr;
    int path_count = 0;
    bool multiple_files = false;
};

// Copies UTF-8 through the last complete codepoint that fits. Returns false on truncation.
bool px_set_event_text(px_event_t* event, const char* utf8, size_t length);

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// RENDER CONTEXT
// ─────────────────────────────────────────────────────────────────────────────────────────────────
// Writable premultiplied BGRA device pixels, valid for the duration of paint.
struct px_pixel_buffer {
    uint32_t* pixels = nullptr;
    int width = 0;
    int height = 0;
    int row_pixels = 0;
    size_t row_bytes() const { return static_cast<size_t>(row_pixels) * sizeof(uint32_t); }
};

class px_render_context {
public:
    virtual ~px_render_context() = default;

    virtual void draw_rect(rect area, fill_mode fill) = 0;
    void draw_rect(rect area, color value) { draw_rect(area, fill_mode(value)); }

    // Text positions are alphabetic baselines in px's logical, top-left-origin, y-down coordinate
    // space. To place a line by its top edge, add the font's positive ascent to that edge.
    // Sublime's UI-text convenience path shapes the entire substring once through the px_font_t's
    // fx_font, then dispatches that layout to the active renderer. Cached controls such as labels
    // keep and draw an fx_layout directly instead.
    virtual void draw_text(px_font_t* font,
                           vec2 position,
                           color value,
                           std::string_view utf8,
                           bool subpixel_positioning = true);
    virtual void draw_shaped_text(px_font_t* font,
                                  vec2 position,
                                  color value,
                                  fx_layout* layout,
                                  bool subpixel_positioning) = 0;
    virtual void draw_shaped_text_faded(px_font_t* font,
                                        vec2 position,
                                        color value,
                                        fx_layout* layout,
                                        bool subpixel_positioning,
                                        float fade_start,
                                        float fade_end) {
        draw_shaped_text(font, position, value, layout, subpixel_positioning);
    }
    virtual void draw_shaped_text_clipped(px_font_t* font,
                                          vec2 position,
                                          color value,
                                          fx_layout* layout,
                                          bool subpixel_positioning,
                                          float clip_start,
                                          float clip_end) {
        draw_shaped_text(font, position, value, layout, subpixel_positioning);
    }

    // Transform operations compose exactly as ST's GL implementation does: translation is first
    // multiplied by the current scale, while scale multiplies the current scale component-wise.
    virtual void translate(double x, double y) = 0;
    virtual void scale(double x, double y) = 0;

    // Intersects the current device-pixel clip with a transformed logical rectangle. GPU glyphs
    // capture that clip per instance; state-backed primitives apply it immediately.
    virtual void restrict_clip_rect(rect area) = 0;
    virtual void push_state(bool preserve_batch) = 0;
    virtual void pop_state() = 0;

    virtual bool get_buffer(px_pixel_buffer* buffer) {
        buffer->pixels = nullptr;
        return false;
    }
    virtual vec2 get_translation() = 0;
    virtual vec2 get_scale() = 0;
    virtual recti get_clip_rect() = 0;
    virtual double dpi_scale_factor() = 0;

    using draw_callback = void (*)(px_render_context*, const void*, size_t, const void*, size_t);
    virtual void draw_custom(rect,
                             const void* data,
                             size_t size,
                             const void* extra,
                             size_t extra_size,
                             draw_callback draw) {
        draw(this, data, size, extra, extra_size);
    }

    virtual bool supports_batching() const { return false; }
    virtual void begin_text_batch() {}
    virtual void end_text_batch() {}
    virtual void begin_rect_batch() {}
    virtual void end_rect_batch() {}
    virtual void begin_line_batch() {}
    virtual void end_line_batch() {}
};

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// WINDOW EVENT HANDLER
// ─────────────────────────────────────────────────────────────────────────────────────────────────
// Window callbacks, ordered as in build 4212. Drag-and-drop exposes file paths.
class px_window_event_handler {
public:
    virtual ~px_window_event_handler() = default;

    // Returns true if the event was consumed.
    virtual bool handle_event(px_event_t* event) = 0;

    // The target is ready to draw. Bounds and dirty rectangles are in window-space points.
    virtual void paint(px_render_context* rc, rect bounds, const rect* dirty, int dirty_count) = 0;

    // Called immediately before a paint. Where ST reconciles layout so paint() can stay pure.
    virtual void pre_paint() {}

    // The event loop is about to block. Last chance to flush lazy work.
    virtual void pre_sleep() {}

    // Fast path for quit: may the window close without asking the user anything?
    virtual bool can_close_without_prompt() { return true; }

    // Complete the close request, prompting if needed.
    virtual void try_close(base::function<void(bool) &&>&& done) { std::move(done)(true); }

    // Returns the cursor for a window-space point.
    virtual px_cursor_t calculate_cursor(vec2 pos) { return PX_CURSOR_ARROW; }

    virtual bool drag_drop_enter(vec2 pos, const char* const* paths, int count) { return false; }
    virtual bool drag_drop_motion(vec2 pos, const char* const* paths, int count) { return false; }
    virtual void drag_drop_exit() {}
    virtual bool drag_drop_accept(vec2 pos, const char* const* paths, int count) { return false; }

    // Driven by the platform's display clock. `now` uses the same monotonic clock as px_now().
    virtual void animation_tick(double now) {}

    // The IME target, or null if this window takes no text input.
    virtual px_input_client* get_input_client() { return nullptr; }

    virtual bool accepts_click_through(vec2 pos) { return true; }
};

// A no-op implementation, so a px_window_t never holds a null handler. ST ships the same thing as
// dummy_px_window_event_handler.
class dummy_px_window_event_handler : public px_window_event_handler {
public:
    bool handle_event(px_event_t*) override { return false; }
    void paint(px_render_context*, rect, const rect*, int) override {}
};

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// IME
// ─────────────────────────────────────────────────────────────────────────────────────────────────
// PXView conforms to NSTextInputClient and forwards to whatever get_input_client() returns. ST's
// px_input_client is 19 virtuals; this is the subset NSTextInputClient actually requires.
// Ranges are UTF-16 offsets, because that is the currency NSTextInputClient speaks.
struct px_range_t {
    int64_t location = -1;  // -1 means NSNotFound
    int64_t length = 0;

    static px_range_t none() { return px_range_t{-1, 0}; }
    bool valid() const { return location >= 0; }
};

class px_input_client {
public:
    virtual ~px_input_client() = default;

    // Committed text. `replacement` may be invalid, meaning "replace the current selection".
    virtual void insert_text(const char* utf8, px_range_t replacement) = 0;

    // In-progress composition.
    virtual void set_marked_text(const char* utf8,
                                 px_range_t selected,
                                 px_range_t replacement) = 0;
    virtual void unmark_text() = 0;
    virtual bool has_marked_text() const = 0;
    virtual px_range_t marked_range() const = 0;
    virtual px_range_t selected_range() const = 0;

    // Window-space rect (points) of the given range, for positioning the candidate window.
    virtual rect first_rect_for_range(px_range_t range, px_range_t* actual) = 0;

    // Inverse mapping, for mouse-driven candidate selection.
    virtual int64_t character_index_for_point(vec2 pos) = 0;

    // Editor-side commands the input method requests by selector (e.g. "moveLeft:").
    virtual void do_command(const char* selector_name) = 0;
};

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// APPLICATION-LEVEL INBOUND INTERFACE
// ─────────────────────────────────────────────────────────────────────────────────────────────────
// ST's px_application_event_handler, implemented there by `window_list`.
class px_application_event_handler {
public:
    virtual ~px_application_event_handler() = default;

    virtual void open_files(const char* const* paths, int count) {}
    virtual void new_file() {}
    virtual bool can_quit_without_prompt() { return true; }
    virtual void try_quit(base::function<void(bool) &&>&& done) { std::move(done)(true); }
    virtual void appearance_changed() {}
};

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// APP -> OS: FLAT C API OVER OPAQUE HANDLES
// ─────────────────────────────────────────────────────────────────────────────────────────────────
enum : uint32_t {
    PX_WINDOW_RESIZABLE = 1u << 0,
    PX_WINDOW_TITLED = 1u << 1,
    PX_WINDOW_CLOSABLE = 1u << 2,
    PX_WINDOW_MINIATURIZABLE = 1u << 3,

    // Use the software drawing path in PXView. Sublime's 0x119 drag
    // helper omits its 0x20000 OpenGL-enable flag, so its cached texture window takes this path
    // even though the editor's main windows use GL.
    PX_WINDOW_SOFTWARE = 1u << 16,

    // Native surface properties used by Sublime's internal drag window. These are creation flags,
    // rather than post-creation mutations, because AppKit chooses backing/window-server behavior
    // while the content view is attached.
    PX_WINDOW_POPUP_LEVEL = 1u << 17,
    PX_WINDOW_TRANSPARENT = 1u << 18,

    PX_WINDOW_DEFAULT =
        PX_WINDOW_RESIZABLE | PX_WINDOW_TITLED | PX_WINDOW_CLOSABLE | PX_WINDOW_MINIATURIZABLE,
};

enum : uint32_t {
    PX_FONT_NORMAL = 0,
    PX_FONT_BOLD = 1u << 0,
    PX_FONT_ITALIC = 1u << 1,
    PX_FONT_GLOW = 1u << 8,
};

// Set PX_SKIA=1 in the environment to take the Skia software path, mirroring the pxw->use_gl flag
// that -[PXView makeBackingLayer] branches on. On macOS the default backing is CAMetalLayer with
// metal_render_context, which has no ST counterpart; PX_GL=1 selects ST's CAOpenGLLayer instead.
void px_init(const char* app_name, const char* bundle_id, int argc, char** argv, uint32_t flags);
void px_set_application_event_handler(px_application_event_handler* handler);
void px_run_event_loop();
void px_exit_event_loop();

// Fonts are process-cached and returned at stable addresses, matching ST's font_key -> px_font_t
// map. Callers do not destroy them individually.
px_font_t* px_create_font(const char* family, float size, uint32_t attrs = PX_FONT_NORMAL);
float px_font_em_width(px_font_t* font);
bool px_font_is_monospace(px_font_t* font);
px_font_metrics px_font_get_metrics(px_font_t* font);
std::unique_ptr<fx_layout> px_shape_text(px_font_t* font, std::string_view utf8);
std::unique_ptr<fx_layout> px_shape_text(px_font_t* font, std::u32string_view utf32);

// The handler must outlive the window. Passing null installs the dummy handler.
px_window_t* px_create_window(px_window_event_handler* handler,
                              px_window_t* parent,
                              double width,
                              double height,
                              const char* title,
                              fcolor background,
                              uint32_t flags);
void px_destroy_window(px_window_t* window);

void px_show_window(px_window_t* window);
void px_show_window_without_focus(px_window_t* window);
void px_hide_window(px_window_t* window);
void px_close_window(px_window_t* window);

void px_set_window_title(px_window_t* window, const char* title);
vec2 px_window_size(px_window_t* window);
vec2 px_window_position(px_window_t* window);
void px_set_window_size(px_window_t* window, double width, double height);
void px_set_window_position(px_window_t* window, vec2 position);
void px_set_window_maximized(px_window_t* window, bool maximized);
double px_window_dpi_scale_factor(px_window_t* window);
void px_set_full_screen(px_window_t* window, bool full_screen);

// Starts or stops the platform's display clock, which drives animation_tick. Off until asked, as
// in ST, where the display link runs only while something is animating; an event-driven window
// never pays for it.
void px_set_animating(px_window_t* window, bool animating);

// Optional presentation telemetry. On the macOS Metal backend, the callback runs on the main
// thread after Core Animation reports that a drawable reached the display. Other backends do not
// currently report presentation. Passing an empty function disables the observer.
void px_set_frame_presented_callback(
    px_window_t* window, base::copyable_function<void(uint64_t frame_id, double presented_time)>&& callback);
// Valid only during px_window_event_handler::paint; zero on backends without frame telemetry.
uint64_t px_current_frame_id(px_window_t* window);
// Accumulates into the window's dirty list. Flushed to setNeedsDisplayInRect: after the current
// event settles, exactly as ST's flush_dirty_rects does.
void px_mark_rect_dirty(px_window_t* window, rect r);
void px_mark_dirty(px_window_t* window);

// Copies window-space cursor regions. An empty list restores handler-only hit testing.
void px_set_tracking_rects(px_window_t* window, const px_tracking_rect_t* regions, int count);
// Pin the cursor during a drag. Reset resumes region and handler hit testing.
void px_set_cursor(px_window_t* window, px_cursor_t cursor);
void px_reset_cursor(px_window_t* window);

// Runs callbacks in FIFO order on the main thread after event dispatch and before drawing.
// A callback queued during a drain runs after those already waiting in that drain.
void px_callback_after_event(base::function<void() &&>&& fn);
void px_set_timeout(base::function<void() &&>&& fn, int milliseconds);

bool px_os_in_dark_mode();
double px_caret_blink_time();  // seconds; 0 means "do not blink"
void px_show_error(px_window_t* parent, const char* message);
void px_open_url(const char* url);

struct px_watch_t;
using px_watch_callback = void (*)(const char* directory, bool must_scan_subdirs, void* context);
inline constexpr unsigned PX_WATCH_SYMLINK = 0x2;
inline constexpr unsigned PX_WATCH_FLAGS_UNKNOWN = ~0u;

// Register, receive events, and cancel on the same run-loop thread. Returns null if setup fails.
// Notifications use the registered directory spelling. The string is valid during the callback.
px_watch_t* px_watch_dir(const char* path, px_watch_callback notify, void* context);
// Call with a discovered directory's path (relative to the working directory or absolute).
// Advise each directory before listing it. Linux subscribes per directory.
// Advising a directory symlink delivers target events under the logical path.
void px_watch_advise_subdir(px_watch_t* watch, const char* path, unsigned flags = PX_WATCH_FLAGS_UNKNOWN);
// Safe inside notify. The handle is consumed and subsequent notifications are suppressed.
void px_cancel_watch(px_watch_t* watch);

// Monotonic seconds. The epoch is platform-defined.
double px_now();
