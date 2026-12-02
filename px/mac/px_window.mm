#include "px/mac/px_mac_private.h"
#include "px/skia_render_context.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

// Called unconditionally by Sublime immediately after NSWindow initialization. AppKit still
// implements this private selector despite no longer declaring it in the public SDK.
@interface NSWindow (PXOptimizedDrawing)
- (void)useOptimizedDrawing:(BOOL)flag;
@end

namespace {

// In 4212 only PXView's software draw updates g_last_time_draw_finished.
double last_software_paint = 0.0;

// 4212 accepts the legacy Finder filename list. Current sources also offer file URLs.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
NSPasteboardType const filename_list_type = NSFilenamesPboardType;
#pragma clang diagnostic pop

bool has_file_drop(NSPasteboard* pasteboard) {
    return [pasteboard.types containsObject:filename_list_type] ||
           [pasteboard.types containsObject:NSPasteboardTypeFileURL];
}

NSCursor* ns_cursor(px_cursor_t cursor) {
    switch (cursor) {
    case PX_CURSOR_INVERSE_IBEAM:
    case PX_CURSOR_IBEAM:
        return [NSCursor IBeamCursor];
    case PX_CURSOR_CROSSHAIR:
        return [NSCursor crosshairCursor];
    case PX_CURSOR_POINTING_HAND:
        return [NSCursor pointingHandCursor];
    case PX_CURSOR_RESIZE_LEFT_RIGHT:
        return [NSCursor resizeLeftRightCursor];
    case PX_CURSOR_RESIZE_UP_DOWN:
        return [NSCursor resizeUpDownCursor];
    case PX_CURSOR_RESIZE_LEFT:
        return NSCursor.resizeLeftCursor;
    case PX_CURSOR_RESIZE_RIGHT:
        return NSCursor.resizeRightCursor;
    case PX_CURSOR_RESIZE_UP:
        return NSCursor.resizeUpCursor;
    case PX_CURSOR_RESIZE_DOWN:
        return NSCursor.resizeDownCursor;
    case PX_CURSOR_ARROW:
        return NSCursor.arrowCursor;
    default:
        return NSCursor.openHandCursor;
    }
}

px_range_t px_range_from_ns(NSRange r) {
    if (r.location == NSNotFound) {
        return px_range_t::none();
    }
    return px_range_t{static_cast<int64_t>(r.location), static_cast<int64_t>(r.length)};
}

NSRange ns_range_from_px(px_range_t r) {
    if (!r.valid()) {
        return NSMakeRange(NSNotFound, 0);
    }
    return NSMakeRange(static_cast<NSUInteger>(r.location), static_cast<NSUInteger>(r.length));
}

uint32_t mouse_modifiers(NSEvent* event) {
    const NSUInteger button = static_cast<NSUInteger>(event.buttonNumber);
    const uint32_t bit = button < 5 ? 1u << button : 0;
    return px_mac_modifiers_from_ns(event.modifierFlags) | bit;
}

rect rect_from_ns(NSRect r) { return {r.origin.x, r.origin.y, r.size.width, r.size.height}; }
NSRect ns_from_rect(rect r) { return NSMakeRect(r.x, r.y, r.w, r.h); }

void flush_dirty_rects(px_window_t* window);
bool send_event(px_window_t* window, px_event_t* event);
void update_display_link(px_window_t* window);

}  // namespace

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// PXView
// ─────────────────────────────────────────────────────────────────────────────────────────────────

@interface PXView : NSView <NSTextInputClient> {
    px_window_t* _pxw;
}
@property(nonatomic, assign) px_window_t* pxw;
- (instancetype)initWithPXW:(px_window_t*)pxw;
- (vec2)pxPointFor:(NSEvent*)event;
@end

@implementation PXView
@synthesize pxw = _pxw;

- (instancetype)initWithPXW:(px_window_t*)pxw {
    self = [super init];
    if (self) {
        _pxw = pxw;
        self.wantsLayer = YES;
    }
    return self;
}

// Top-left origin, so view coordinates match the px coordinate space with no conversion. ST's
// PXView does the same.
- (BOOL)isFlipped {
    return YES;
}

- (BOOL)isOpaque {
    return _pxw && _pxw->window.opaque;
}

- (BOOL)acceptsFirstResponder {
    return YES;
}

- (BOOL)canBecomeKeyView {
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event {
    return _pxw && _pxw->handler->accepts_click_through([self pxPointFor:event]);
}

- (CALayer*)makeBackingLayer {
    if (_pxw && _pxw->backing == px_backing::metal) {
        if (CALayer* layer = px_mac_make_metal_layer(_pxw)) return layer;
        _pxw->backing = px_backing::gl;
    }
    if (_pxw && _pxw->backing == px_backing::gl) {
        if (CALayer* layer = px_mac_make_gl_layer(_pxw)) return layer;
        _pxw->backing = px_backing::software;
    }
    return [super makeBackingLayer];
}

- (void)drawRect:(NSRect)dirtyRect {
    if (!_pxw || _pxw->backing != px_backing::software) return;
    _pxw->has_painted = true;
    _pxw->handler->pre_paint();
    dispatch_post_event_callbacks();
    if (!_pxw) return;

    const rect paint_bounds = rect_from_ns(NSIntersectionRect(dirtyRect, self.bounds));
    if (paint_bounds.empty()) return;
    const NSRect* native_dirty = nullptr;
    NSInteger count = 0;
    [self getRectsBeingDrawn:&native_dirty count:&count];
    std::vector<rect> dirty;
    dirty.reserve(count);
    for (NSInteger i = 0; i < count; ++i) dirty.push_back(rect_from_ns(native_dirty[i]));
    if (dirty.empty()) dirty.push_back(paint_bounds);

    const double dpi_scale = px_window_dpi_scale_factor(_pxw);
    const vec2 logical_size = px_window_size(_pxw);
    const int width = static_cast<int>(logical_size.x * dpi_scale);
    const int height = static_cast<int>(logical_size.y * dpi_scale);
    if (width <= 0 || height <= 0 ||
        static_cast<size_t>(width) > std::numeric_limits<size_t>::max() /
                                         (static_cast<size_t>(height) * sizeof(uint32_t))) {
        return;
    }

    // Reuse the scratch buffer between paints. A nested draw gets its own buffer
    // while the outer paint and its Core Graphics image still reference these pixels.
    static std::vector<uint32_t> scratch;
    std::vector<uint32_t> pixels = std::move(scratch);
    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    pixels.resize(pixel_count);
    if (![self isOpaque]) {
        std::fill(pixels.begin(), pixels.end(), 0u);
    }

    recti pixel_clip{
        std::max(0, static_cast<int>(std::floor(paint_bounds.x * dpi_scale))),
        std::max(0, static_cast<int>(std::floor(paint_bounds.y * dpi_scale))),
        std::min(width, static_cast<int>(std::ceil(paint_bounds.right() * dpi_scale))),
        std::min(height, static_cast<int>(std::ceil(paint_bounds.bottom() * dpi_scale))),
    };
    const size_t row_bytes = static_cast<size_t>(width) * sizeof(uint32_t);
    skia_render_context rc(px_pixel_buffer{pixels.data(), width, height, width}, pixel_clip,
                           dpi_scale);
    if (!rc.valid()) {
        return;
    }
    _pxw->handler->paint(&rc, paint_bounds, dirty.data(), static_cast<int>(dirty.size()));

    if (!_pxw) return;
    CGContextRef destination = NSGraphicsContext.currentContext.CGContext;
    if (!destination) {
        return;
    }
    CGColorSpaceRef color_space = _pxw->window.colorSpace.CGColorSpace;
    if (color_space) {
        CGColorSpaceRetain(color_space);
    } else {
        color_space = CGColorSpaceCreateDeviceRGB();
    }
    if (!color_space) {
        return;
    }
    CGDataProviderRef provider = CGDataProviderCreateWithData(
        nullptr, pixels.data(), row_bytes * static_cast<size_t>(height), nullptr);
    const CGBitmapInfo bitmap_info =
        static_cast<CGBitmapInfo>(static_cast<uint32_t>(kCGImageAlphaPremultipliedFirst) |
                                  static_cast<uint32_t>(kCGBitmapByteOrder32Little));
    CGImageRef image = provider
                           ? CGImageCreate(static_cast<size_t>(width), static_cast<size_t>(height),
                                           8, 32, row_bytes, color_space, bitmap_info, provider,
                                           nullptr, false, kCGRenderingIntentDefault)
                           : nullptr;
    if (image) {
        CGContextSaveGState(destination);
        CGContextClipToRect(destination, CGRectMake(paint_bounds.x, paint_bounds.y, paint_bounds.w,
                                                    paint_bounds.h));
        CGContextTranslateCTM(destination, 0.0, logical_size.y);
        CGContextScaleCTM(destination, 1.0, -1.0);
        CGContextSetBlendMode(destination, kCGBlendModeCopy);
        CGContextDrawImage(destination, CGRectMake(0.0, 0.0, logical_size.x, logical_size.y),
                           image);
        CGContextRestoreGState(destination);
        CGImageRelease(image);
    }
    if (provider) {
        CGDataProviderRelease(provider);
    }
    CGColorSpaceRelease(color_space);
    scratch = std::move(pixels);

    last_software_paint = px_now();
}

// ── tracking ────────────────────────────────────────────────────────────────────────────────────

- (void)resetCursorRects {
    [self discardCursorRects];
    if (!_pxw || _pxw->cursor_locked) return;
    for (const auto& region : _pxw->cursor_regions.rects) {
        [self addCursorRect:ns_from_rect(region.area) cursor:ns_cursor(region.cursor)];
    }
}

- (vec2)pxPointFor:(NSEvent*)event {
    const NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    return {p.x + 0.5, p.y + 0.5};
}

- (BOOL)sendMouseButton:(NSEvent*)event {
    if (!_pxw) return NO;
    px_event_t e{};
    e.type = PX_EVENT_MOUSE_BUTTON;
    e.timestamp = event.timestamp;
    e.pos = [self pxPointFor:event];
    _pxw->mouse_pos = e.pos;
    _pxw->mouse_inside = NSPointInRect(NSMakePoint(e.pos.x, e.pos.y), self.bounds);
    e.button = static_cast<px_mouse_button>(event.buttonNumber + 1);
    e.pressed = event.type == NSEventTypeLeftMouseDown ||
                event.type == NSEventTypeRightMouseDown || event.type == NSEventTypeOtherMouseDown;
    e.click_count = static_cast<int>(event.clickCount);
    e.modifiers = mouse_modifiers(event);
    return send_event(_pxw, &e);
}

- (void)mouseDown:(NSEvent*)event {
    [self sendMouseButton:event];
}
- (void)mouseUp:(NSEvent*)event {
    [self sendMouseButton:event];
}
- (void)rightMouseDown:(NSEvent*)event {
    if (![self sendMouseButton:event]) [super rightMouseDown:event];
}
- (void)rightMouseUp:(NSEvent*)event {
    [self sendMouseButton:event];
}
- (void)otherMouseDown:(NSEvent*)event {
    [self sendMouseButton:event];
}
- (void)otherMouseUp:(NSEvent*)event {
    [self sendMouseButton:event];
}

- (void)mouseMoved:(NSEvent*)event {
    if (!_pxw) return;
    px_event_t e{};
    e.type = PX_EVENT_MOUSE_MOTION;
    e.timestamp = event.timestamp;
    e.pos = [self pxPointFor:event];
    _pxw->mouse_pos = e.pos;
    _pxw->mouse_inside = NSPointInRect(NSMakePoint(e.pos.x, e.pos.y), self.bounds);
    e.modifiers = mouse_modifiers(event);
    send_event(_pxw, &e);
}
- (void)mouseDragged:(NSEvent*)event {
    [self mouseMoved:event];
}
- (void)rightMouseDragged:(NSEvent*)event {
    [self mouseMoved:event];
}
- (void)otherMouseDragged:(NSEvent*)event {
    [self mouseMoved:event];
}

- (void)mouseEntered:(NSEvent*)event {
    if (!_pxw) return;
    _pxw->mouse_pos = [self pxPointFor:event];
    _pxw->mouse_inside = true;
}

- (void)mouseExited:(NSEvent*)event {
    if (!_pxw) return;
    _pxw->mouse_inside = false;
    px_event_t e{};
    e.type = PX_EVENT_MOUSE_LEAVE;
    e.timestamp = event.timestamp;
    e.pos = [self pxPointFor:event];
    e.modifiers = px_mac_modifiers_from_ns(event.modifierFlags);
    send_event(_pxw, &e);
}

- (void)scrollWheel:(NSEvent*)event {
    px_event_t e{};
    e.type = PX_EVENT_SCROLL;
    e.timestamp = event.timestamp;
    e.pos = [self pxPointFor:event];
    e.modifiers = px_mac_modifiers_from_ns(event.modifierFlags);
    e.precise_scroll = event.hasPreciseScrollingDeltas == YES;
    const vec2 delta{-event.scrollingDeltaX, -event.scrollingDeltaY};
    const NSEventPhase phase = event.phase;
    if (e.precise_scroll) {
        if (phase != NSEventPhaseCancelled) e.precise_delta = delta;
        e.scroll_delta = {-e.precise_delta.x, -e.precise_delta.y};
    } else {
        e.wheel_delta = delta;
        e.scroll_delta = {-16 * delta.x, -16 * delta.y};
    }
    switch (phase) {
    case NSEventPhaseBegan:
        e.scroll_phase = px_scroll_phase::began;
        break;
    case NSEventPhaseStationary:
        e.scroll_phase = px_scroll_phase::stationary;
        break;
    case NSEventPhaseChanged:
        e.scroll_phase = px_scroll_phase::changed;
        break;
    case NSEventPhaseEnded:
        e.scroll_phase = px_scroll_phase::ended;
        break;
    case NSEventPhaseCancelled:
        e.scroll_phase = px_scroll_phase::cancelled;
        break;
    default:
        break;
    }
    const NSEventPhase momentum = event.momentumPhase;
    if (momentum == NSEventPhaseBegan) e.scroll_phase = px_scroll_phase::began;
    if (momentum == NSEventPhaseEnded) e.scroll_phase = px_scroll_phase::ended;
    send_event(_pxw, &e);
}

// ── keyboard ────────────────────────────────────────────────────────────────────────────────────

- (void)keyDown:(NSEvent*)event {
    [NSCursor setHiddenUntilMouseMoves:YES];

    px_event_t e{};
    e.type = PX_EVENT_KEY;
    e.timestamp = event.timestamp;
    e.key = px_mac_keycode_to_px_key(event.charactersIgnoringModifiers, event.keyCode,
                                     event.modifierFlags);
    e.modifiers = px_mac_modifiers_from_ns(event.modifierFlags);
    e.pressed = true;
    e.repeat = event.isARepeat == YES;

    // Bindings get first refusal, then the input context, as in ST: an editor needs it this way,
    // or Cmd-S would type an 's'. During a composition the input context goes first instead, and
    // the key reaches the app only if the input method declined it.
    BOOL hadMarkedText = [self hasMarkedText];
    if (!hadMarkedText && send_event(_pxw, &e)) {
        [self.inputContext discardMarkedText];
        return;
    }
    BOOL handled = [self.inputContext handleEvent:event];
    if (hadMarkedText && !handled) {
        send_event(_pxw, &e);
    }
}

- (void)keyUp:(NSEvent*)event {
    px_event_t e{};
    e.type = PX_EVENT_KEY;
    e.timestamp = event.timestamp;
    e.key = px_mac_keycode_to_px_key(event.charactersIgnoringModifiers, event.keyCode,
                                     event.modifierFlags);
    e.modifiers = px_mac_modifiers_from_ns(event.modifierFlags);
    e.pressed = false;
    send_event(_pxw, &e);
}

- (void)flagsChanged:(NSEvent*)event {
    // A modifier-only transition. Reported as a key event with no key so the app can refresh any
    // modifier-dependent state (hover decorations, alt-drag modes).
    px_event_t e{};
    e.type = PX_EVENT_KEY;
    e.timestamp = event.timestamp;
    e.key = PX_KEY_NONE;
    e.modifiers = px_mac_modifiers_from_ns(event.modifierFlags);
    send_event(_pxw, &e);
}

// ── drag and drop ───────────────────────────────────────────────────────────────────────────────

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    return _pxw && has_file_drop(sender.draggingPasteboard) ? NSDragOperationGeneric
                                                            : NSDragOperationNone;
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
    return [self draggingEntered:sender];
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSPasteboard* pasteboard = sender.draggingPasteboard;
    if (!_pxw || !has_file_drop(pasteboard)) return NO;

    NSArray<NSString*>* paths = [pasteboard propertyListForType:filename_list_type];
    NSArray<NSURL*>* urls = nil;
    if (!paths) {
        urls = [pasteboard readObjectsForClasses:@[ NSURL.class ]
                                         options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
    }
    const NSPoint point = [self convertPoint:sender.draggingLocation fromView:nil];
    NSUInteger count = paths ? paths.count : urls.count;
    for (NSUInteger i = 0; _pxw && i < count; ++i) {
        NSURL* url = paths ? [NSURL fileURLWithPath:paths[i]] : urls[i];
        NSURL* resolved = [NSURL URLByResolvingAliasFileAtURL:url
                                                      options:NSURLBookmarkResolutionWithoutUI
                                                        error:nil];
        NSString* __attribute__((objc_precise_lifetime)) path = (resolved ?: url).path;
        const char* filename = path.UTF8String;
        if (!filename) continue;
        px_event_t e{};
        e.type = PX_EVENT_DROP_FILES;
        e.pos = {point.x, point.y};
        e.paths = &filename;
        e.path_count = 1;
        e.multiple_files = count > 1;
        send_event(_pxw, &e);
    }
    return YES;
}

// ── NSTextInputClient, forwarded to px_input_client
// ──────────────────────────────────────────────

- (px_input_client*)inputClient {
    return (_pxw && _pxw->handler) ? _pxw->handler->get_input_client() : nullptr;
}

- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {
    NSString* text = [string isKindOfClass:[NSAttributedString class]]
                         ? static_cast<NSAttributedString*>(string).string
                         : static_cast<NSString*>(string);
    if (px_input_client* client = [self inputClient]) {
        client->insert_text(text.UTF8String, px_range_from_ns(replacementRange));
        return;
    }

    // No IME client installed: still report the text, as a character event (tag 1, WM_CHAR's tag).
    px_event_t e{};
    e.type = PX_EVENT_CHARACTER;
    const char* utf8 = text.UTF8String;
    px_set_event_text(&e, utf8 ? utf8 : "", utf8 ? std::strlen(utf8) : 0);
    send_event(_pxw, &e);
}

- (void)doCommandBySelector:(SEL)selector {
    if (px_input_client* client = [self inputClient]) {
        client->do_command(sel_getName(selector));
    }
}

- (void)setMarkedText:(id)string
        selectedRange:(NSRange)selectedRange
     replacementRange:(NSRange)replacementRange {
    NSString* text = [string isKindOfClass:[NSAttributedString class]]
                         ? static_cast<NSAttributedString*>(string).string
                         : static_cast<NSString*>(string);
    if (px_input_client* client = [self inputClient]) {
        client->set_marked_text(text.UTF8String, px_range_from_ns(selectedRange),
                                px_range_from_ns(replacementRange));
    }
}

- (void)unmarkText {
    if (px_input_client* client = [self inputClient]) {
        client->unmark_text();
    }
}

- (BOOL)hasMarkedText {
    px_input_client* client = [self inputClient];
    return (client && client->has_marked_text()) ? YES : NO;
}

- (NSRange)markedRange {
    px_input_client* client = [self inputClient];
    return client ? ns_range_from_px(client->marked_range()) : NSMakeRange(NSNotFound, 0);
}

- (NSRange)selectedRange {
    px_input_client* client = [self inputClient];
    return client ? ns_range_from_px(client->selected_range()) : NSMakeRange(NSNotFound, 0);
}

- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range
                                               actualRange:(NSRangePointer)actualRange {
    if (actualRange) {
        *actualRange = NSMakeRange(NSNotFound, 0);
    }
    return nil;
}

- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText {
    return @[];
}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    px_input_client* client = [self inputClient];
    if (!client) {
        if (actualRange) {
            *actualRange = NSMakeRange(NSNotFound, 0);
        }
        return NSZeroRect;
    }
    px_range_t actual = px_range_t::none();
    const rect r = client->first_rect_for_range(px_range_from_ns(range), &actual);
    if (actualRange) {
        *actualRange = ns_range_from_px(actual);
    }
    // px space (points, top-left) -> view -> window -> screen.
    const NSRect in_view = ns_from_rect(r);
    const NSRect in_window = [self convertRect:in_view toView:nil];
    return [self.window convertRectToScreen:in_window];
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
    px_input_client* client = [self inputClient];
    if (!client) {
        return NSNotFound;
    }
    const NSRect on_screen = NSMakeRect(point.x, point.y, 0, 0);
    const NSRect in_window = [self.window convertRectFromScreen:on_screen];
    const NSPoint in_view = [self convertPoint:in_window.origin fromView:nil];
    const int64_t index = client->character_index_for_point(vec2{in_view.x, in_view.y});
    return index < 0 ? NSNotFound : static_cast<NSUInteger>(index);
}

@end

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// PXWindow / PXWindowDelegate
// ─────────────────────────────────────────────────────────────────────────────────────────────────

@implementation PXWindow
@synthesize pxWindow = _pxWindow;

// ST overrides only a handful of NSWindow methods; keeping the subclass lets a borderless or
// custom-title-bar window still take key focus.
- (BOOL)canBecomeKeyWindow {
    return YES;
}

- (BOOL)canBecomeMainWindow {
    return YES;
}

@end

@interface PXWindowDelegate : NSObject <NSWindowDelegate> {
    px_window_t* _pxw;
}
@property(nonatomic, assign) px_window_t* pxw;
- (instancetype)initWithPXW:(px_window_t*)pxw;
@end

@implementation PXWindowDelegate
@synthesize pxw = _pxw;

- (instancetype)initWithPXW:(px_window_t*)pxw {
    self = [super init];
    if (self) {
        _pxw = pxw;
    }
    return self;
}

- (void)windowDidResize:(NSNotification*)notification {
    if (!_pxw) {
        return;
    }
    const vec2 size = px_window_size(_pxw);
    if (_pxw->backing != px_backing::software) px_mark_dirty(_pxw);

    px_event_t e{};
    e.type = PX_EVENT_RESIZE;  // tag 8, matching WM_SIZE
    e.size = size;
    e.dpi_scale_factor = px_window_dpi_scale_factor(_pxw);
    send_event(_pxw, &e);
}

- (void)windowDidChangeBackingProperties:(NSNotification*)notification {
    if (!_pxw) {
        return;
    }
    const double scale = px_window_dpi_scale_factor(_pxw);
    if (scale == [notification.userInfo[NSBackingPropertyOldScaleFactorKey] doubleValue]) return;
    if (_pxw->backing != px_backing::software) {
        _pxw->view.layer.contentsScale = scale;
    }

    px_event_t e{};
    e.type = PX_EVENT_DPI_CHANGED;  // tag 10, matching WM_DPICHANGED
    e.size = px_window_size(_pxw);
    e.dpi_scale_factor = scale;
    px_mark_dirty(_pxw);
    send_event(_pxw, &e);
}

- (void)windowDidChangeScreen:(NSNotification*)notification {
    update_display_link(_pxw);
}

- (void)windowDidBecomeKey:(NSNotification*)notification {
    px_event_t e{};
    e.type = PX_EVENT_FOCUS_GAINED;  // tag 13, matching WM_SETFOCUS
    send_event(_pxw, &e);
}

- (void)windowDidResignKey:(NSNotification*)notification {
    px_event_t e{};
    e.type = PX_EVENT_FOCUS_LOST;  // tag 14, matching WM_KILLFOCUS
    send_event(_pxw, &e);
}

- (BOOL)windowShouldClose:(NSWindow*)sender {
    if (!_pxw || !_pxw->handler) {
        return YES;
    }
    PXWindow* native = _pxw->window;
    const bool immediate = _pxw->handler->can_close_without_prompt();
    _pxw->handler->try_close([native, immediate](bool approved) {
        if (approved && !immediate) px_close_window(native.pxWindow);
    });
    return immediate;
}

- (void)windowWillClose:(NSNotification*)notification {
    if (!_pxw) {
        return;
    }
    px_event_t e{};
    e.type = PX_EVENT_DESTROY;  // tag 9, matching WM_DESTROY
    _pxw->closing = true;
    send_event(_pxw, &e);
}

@end

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// THE FUNNEL
// ─────────────────────────────────────────────────────────────────────────────────────────────────

namespace {

bool send_event(px_window_t* window, px_event_t* event) {
    if (!window) return false;
    PXWindow* native = window->window;
    event->window = window;
    if (event->timestamp == 0.0) event->timestamp = px_now();
    const bool handled = window->handler->handle_event(event);
    if (native.pxWindow && !window->closing && event->type >= PX_EVENT_MOUSE_BUTTON &&
        window->has_painted && px_now() - last_software_paint > 1.0 / 60.0) {
        window->handler->pre_sleep();
        flush_dirty_rects(native.pxWindow);
    }
    dispatch_post_event_callbacks();
    return handled;
}

void flush_dirty_rects(px_window_t* window) {
    if (!window || window->dirty.empty()) return;
    if (window->backing == px_backing::software) {
        std::vector<rect> dirty;
        dirty.swap(window->dirty);
        for (rect r : dirty) [window->view setNeedsDisplayInRect:ns_from_rect(r)];
    } else {
        CALayer* layer = window->view.layer;
        while (window->invalidated_count < window->dirty.size()) {
            rect r = window->dirty[window->invalidated_count++];
            [layer setNeedsDisplayInRect:ns_from_rect(r)];
        }
    }
}

void update_cursor(px_window_t* window) {
    if (window && !window->cursor_locked && window->mouse_inside && window->window.keyWindow) {
        const vec2 point{std::trunc(window->mouse_pos.x), std::trunc(window->mouse_pos.y)};
        [ns_cursor(window->cursor_regions.cursor_at(point, *window->handler)) set];
    }
}

void before_waiting_callback(CFRunLoopObserverRef, CFRunLoopActivity, void*) {
    for (NSWindow* native in NSApp.windows) {
        if (![native isKindOfClass:PXWindow.class]) continue;
        PXWindow* px = static_cast<PXWindow*>(native);
        px_window_t* window = px.pxWindow;
        if (!window || window->closing) continue;
        window->handler->pre_sleep();
        flush_dirty_rects(px.pxWindow);
        update_cursor(px.pxWindow);
    }
    dispatch_post_event_callbacks();
}

}  // namespace

void px_mac_install_before_waiting_observer() {
    static bool installed = false;
    if (installed) {
        return;
    }

    CFRunLoopObserverContext context{};
    CFRunLoopObserverRef observer = CFRunLoopObserverCreate(
        kCFAllocatorDefault, kCFRunLoopBeforeWaiting, true, 0, &before_waiting_callback, &context);
    if (!observer) {
        return;
    }
    CFRunLoopAddObserver(CFRunLoopGetCurrent(), observer, kCFRunLoopCommonModes);
    CFRelease(observer);  // The run loop owns its reference for the process lifetime.
    installed = true;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace {

CVReturn display_link_callback(CVDisplayLinkRef link,
                               const CVTimeStamp* now,
                               const CVTimeStamp* output_time,
                               CVOptionFlags flags_in,
                               CVOptionFlags* flags_out,
                               void* context) {
    PXWindow* native = (__bridge PXWindow*)context;
    native->animationTime.store(px_mac_host_time_seconds(output_time->hostTime));
    if (!native->tickPending.exchange(true)) {
        dispatch_async(dispatch_get_main_queue(), ^{
          native->tickPending.store(false);
          px_window_t* window = native.pxWindow;
          if (window && !window->closing && CVDisplayLinkIsRunning(window->display_link)) {
              window->handler->animation_tick(native->animationTime.load());
          }
        });
    }
    return kCVReturnSuccess;
}

void update_display_link(px_window_t* window) {
    if (!window || !window->display_link || !window->window.screen) {
        return;
    }
    NSNumber* screen_number = window->window.screen.deviceDescription[@"NSScreenNumber"];
    if (screen_number) {
        CVDisplayLinkSetCurrentCGDisplay(window->display_link, screen_number.unsignedIntValue);
    }
}

}  // namespace

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// FLAT API: WINDOWS
// ─────────────────────────────────────────────────────────────────────────────────────────────────

px_window_t* px_create_window(px_window_event_handler* handler,
                              px_window_t* parent,
                              double width,
                              double height,
                              const char* title,
                              fcolor background,
                              uint32_t flags) {
    px_window_t* pxw = new px_window_t();
    static dummy_px_window_event_handler dummy_handler;
    pxw->handler = handler ? handler : &dummy_handler;
    if (getenv("PX_SKIA") || (flags & PX_WINDOW_SOFTWARE)) {
        pxw->backing = px_backing::software;
    } else if (getenv("PX_GL")) {
        pxw->backing = px_backing::gl;
    }

    NSWindowStyleMask mask = 0;
    if (flags & PX_WINDOW_TITLED) mask |= NSWindowStyleMaskTitled;
    if (flags & PX_WINDOW_CLOSABLE) mask |= NSWindowStyleMaskClosable;
    if (flags & PX_WINDOW_RESIZABLE) mask |= NSWindowStyleMaskResizable;
    if (flags & PX_WINDOW_MINIATURIZABLE) mask |= NSWindowStyleMaskMiniaturizable;

    pxw->window = [[PXWindow alloc] initWithContentRect:NSMakeRect(0, 0, width, height)
                                              styleMask:mask
                                                backing:NSBackingStoreBuffered
                                                  defer:NO
                                                 screen:NSScreen.mainScreen];
    pxw->window.pxWindow = pxw;
    pxw->parent = parent ? parent->window : nil;
    [pxw->window useOptimizedDrawing:YES];
    pxw->window.acceptsMouseMovedEvents = YES;
    if (flags & PX_WINDOW_POPUP_LEVEL) {
        pxw->window.level = static_cast<NSWindowLevel>(101);
    }
    if (flags & PX_WINDOW_TRANSPARENT) {
        pxw->window.opaque = NO;
        pxw->window.hasShadow = NO;
        pxw->window.backgroundColor = NSColor.clearColor;
    }
    pxw->window.releasedWhenClosed = NO;
    pxw->window.title = title ? @(title) : @"";
    if (CVDisplayLinkCreateWithActiveCGDisplays(&pxw->display_link) == kCVReturnSuccess) {
        if (CVDisplayLinkSetOutputCallback(pxw->display_link, display_link_callback,
                                           (__bridge void*)pxw->window) != kCVReturnSuccess) {
            CVDisplayLinkRelease(pxw->display_link);
            pxw->display_link = nullptr;
        }
        update_display_link(pxw);
    }

    pxw->view = [[PXView alloc] initWithPXW:pxw];
    pxw->window.contentView = pxw->view;
    // NSTrackingInVisibleRect keeps the area current as the view resizes.
    const NSTrackingAreaOptions tracking = NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved |
                                           NSTrackingActiveAlways | NSTrackingInVisibleRect;
    [pxw->view addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect
                                                            options:tracking
                                                              owner:pxw->view
                                                           userInfo:nil]];
    [pxw->view registerForDraggedTypes:@[ filename_list_type, NSPasteboardTypeFileURL ]];

    pxw->delegate = [[PXWindowDelegate alloc] initWithPXW:pxw];
    pxw->window.delegate = pxw->delegate;

    [pxw->window center];

    return pxw;
}

void px_destroy_window(px_window_t* window) {
    if (!window) {
        return;
    }
    if (window->display_link) {
        CVDisplayLinkStop(window->display_link);
        CVDisplayLinkRelease(window->display_link);
        window->display_link = nullptr;
    }
    window->window.pxWindow = nullptr;
    window->view.pxw = nullptr;
    window->delegate.pxw = nullptr;
    window->window.delegate = nil;
    window->delegate = nil;
    window->view = nil;
    [window->window close];
    window->window = nil;

    delete window;
}

namespace {

void show_window(px_window_t* window, bool focus) {
    if (!window) return;
    PXWindow* native = window->window;
    PXWindow* parent = window->parent;
    if (focus) {
        if (getenv("PX_FULLSCREEN")) px_set_full_screen(window, true);
        if (!native.isMiniaturized) [native makeKeyAndOrderFront:nil];
    } else {
        [native orderFront:nil];
    }
    if (!native.pxWindow) return;
    [native makeFirstResponder:native.contentView];
    if (focus && (native.styleMask & NSWindowStyleMaskFullScreen) &&
        native.tabbingMode == NSWindowTabbingModeDisallowed) {
        [NSApp activateIgnoringOtherApps:YES];
    }
    if (native.pxWindow && parent.pxWindow && !native.parentWindow) {
        [parent addChildWindow:native ordered:NSWindowAbove];
    }
}

}  // namespace

void px_show_window(px_window_t* window) { show_window(window, true); }
void px_show_window_without_focus(px_window_t* window) { show_window(window, false); }

void px_hide_window(px_window_t* window) {
    if (window) {
        [window->window orderOut:nil];
    }
}

void px_close_window(px_window_t* window) {
    if (window) {
        [window->window close];
    }
}

void px_set_window_title(px_window_t* window, const char* title) {
    if (window) {
        window->window.title = title ? @(title) : @"";
    }
}

vec2 px_window_size(px_window_t* window) {
    if (!window || !window->view) {
        return vec2{};
    }
    const NSSize size = window->view.bounds.size;
    return vec2{size.width, size.height};
}

vec2 px_window_position(px_window_t* window) {
    if (!window) {
        return vec2{};
    }
    const NSRect frame = window->window.frame;
    const NSRect content = [window->window contentRectForFrameRect:frame];
    // Sublime reports the content rect's top-left, rather than the outer frame's top-left. This
    // lets controls turn an event-local point into screen space by simple addition.
    const CGFloat screen_height = NSScreen.screens.firstObject.frame.size.height;
    return vec2{content.origin.x, screen_height - content.origin.y - content.size.height};
}

void px_set_window_size(px_window_t* window, double width, double height) {
    if (window) {
        NSWindow* native = window->window;
        const NSRect frame = native.frame;
        NSRect resized = [native frameRectForContentRect:NSMakeRect(0, 0, width, height)];
        resized.origin = NSMakePoint(NSMinX(frame), NSMaxY(frame) - NSHeight(resized));
        [native setFrame:resized display:YES];
    }
}

void px_set_window_position(px_window_t* window, vec2 position) {
    if (!window) {
        return;
    }
    const CGFloat screen_height = NSScreen.screens.firstObject.frame.size.height;
    const NSRect frame = window->window.frame;
    const NSRect content = [window->window contentRectForFrameRect:frame];
    [window->window
        setFrameOrigin:NSMakePoint(position.x, screen_height - position.y - content.size.height)];
}

void px_set_window_maximized(px_window_t* window, bool maximized) {
    if (window && window->window && window->window.isZoomed != maximized) {
        [window->window zoom:nil];
    }
}

double px_window_dpi_scale_factor(px_window_t* window) {
    if (!window || !window->window) {
        return 1.0;
    }
    const CGFloat scale = window->window.backingScaleFactor;
    return scale > 0.0 ? scale : 1.0;
}

void px_set_animating(px_window_t* window, bool animating) {
    if (!window || !window->display_link) return;
    const bool running = CVDisplayLinkIsRunning(window->display_link) == YES;
    if (animating && !running) {
        CVDisplayLinkStart(window->display_link);
    } else if (!animating && running) {
        CVDisplayLinkStop(window->display_link);
    }
}

#pragma clang diagnostic pop

void px_set_frame_presented_callback(px_window_t* window,
                                     base::copyable_function<void(uint64_t, double)>&& callback) {
    if (window) {
        window->frame_presented_callback = std::move(callback);
    }
}

uint64_t px_current_frame_id(px_window_t* window) { return window ? window->current_frame_id : 0; }

void px_set_full_screen(px_window_t* window, bool full_screen) {
    if (!window) {
        return;
    }
    const bool is_full = (window->window.styleMask & NSWindowStyleMaskFullScreen) != 0;
    if (is_full != full_screen) {
        [window->window toggleFullScreen:nil];
    }
}

void px_mark_rect_dirty(px_window_t* window, rect r) {
    if (!window || r.empty()) {
        return;
    }
    window->dirty.push_back(r);
}

void px_set_tracking_rects(px_window_t* window, const px_tracking_rect_t* regions, int count) {
    if (!window) return;
    window->cursor_regions.set(regions, count);
    [window->window invalidateCursorRectsForView:window->view];
}

void px_set_cursor(px_window_t* window, px_cursor_t cursor) {
    if (!window) {
        return;
    }
    window->cursor_locked = true;
    [window->view discardCursorRects];
    [ns_cursor(cursor) set];
}

void px_reset_cursor(px_window_t* window) {
    if (!window) {
        return;
    }
    window->cursor_locked = false;
    [window->window invalidateCursorRectsForView:window->view];
    update_cursor(window);
}
