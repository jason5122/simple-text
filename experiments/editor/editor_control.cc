#include "experiments/editor/editor_control.h"

#include "experiments/editor/palette.h"
#include "experiments/editor/syntax_highlighter.h"
#include "text/text_buffer.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace editor {

namespace {

constexpr const char* kBodyFontFamily = "Source Code Pro";
constexpr float kMinimumFontSize = 2.0f;
constexpr float kMaximumFontSize = 128.0f;
constexpr float kStatusBarFontSize = 11.0f;

constexpr double kSidebarWidth = 250.0;
constexpr double kSidebarTopPadding = 10.0;
constexpr double kSidebarLeftPadding = 16.0;
constexpr double kSidebarIndentWidth = 12.0;
constexpr double kSidebarIndentOffset = 5.0;
constexpr double kSidebarRowTopPadding = 3.0;
constexpr double kSidebarRowBottomPadding = 3.0;
constexpr size_t kSelectedSidebarLine = 1;

// The gutter is sized the way Sublime sizes its own (calc_gutter_width in the 4212 binary,
// checked against captures at 8-48px): the line numbers are right-aligned in a box
// ceil(14 + digits * advance('0')) wide, with at least two digits, preceded by the 4px mini-diff
// strip and followed by 3px, another 4px for mini-diff, the 4px "margin" setting and 13px of
// fold buttons. The advance comes from the shaper, which snaps monospace advances to whole
// pixels at 16px and below just as Sublime does, so the width matches at every size.
constexpr double kGutterLeftPadding = 14.0;
constexpr double kGutterNumberPadding = 3.0;
constexpr double kGutterMiniDiffWidth = 4.0;
constexpr double kGutterMargin = 4.0;
constexpr double kGutterFoldButtonWidth = 13.0;
constexpr int kMinimumLineNumberDigits = 2;
constexpr double kMargin = 1.0;
constexpr double kTextTop = 50.0;

constexpr double kScrollbarTop = 38.0;
constexpr double kScrollbarWidth = 7.0;
constexpr double kScrollbarMargin = 4.0;

constexpr double kMinimumThumbHeight = 36.0;
// A press this close to the thumb takes hold of it where it is instead of jumping it under the
// pointer.
constexpr double kThumbGrabMargin = 16.0;

constexpr int digit_count(size_t value) {
    int digits = 1;
    for (; value >= 10; value /= 10) {
        ++digits;
    }
    return digits;
}

// The tab strip along the top of the document area, to the right of the sidebar. Empty for now.
constexpr double kTabStripHeight = 32.0;

// The status bar along the very bottom, below the find panel: a caret position on the left.
constexpr double kStatusBarHeight = 22.0;
constexpr double kStatusBarPadding = 16.0;

constexpr bool has_non_ascii(std::string_view text) {
    for (unsigned char c : text) {
        if (c >= 0x80) {
            return true;
        }
    }
    return false;
}

// Draws a line of the document a run at a time, each run starting where the font's measure of
// the ones before it ends.
void draw_highlighted_line(px_render_context* cx,
                           text::UnicodeFont* font,
                           vec2 position,
                           std::string_view line,
                           const Palette& palette) {
    double x = position.x;
    for (const HighlightedRun& run : highlight_line(line)) {
        font->draw(cx, vec2{x, position.y}, run.text, token_color(palette, run.token), false, {},
                   false, 0.0f, 0.0f);
        x += font->string_width(run.text);
    }
}

}  // namespace

EditorControl::EditorControl(window* window,
                             std::shared_ptr<text::TextBuffer> buffer,
                             px_font_t* sidebar_title_font,
                             px_font_t* sidebar_font,
                             float body_font_size)
    : window_(window),
      buffer_(std::move(buffer)),
      sidebar_title_font_(sidebar_title_font),
      sidebar_font_(sidebar_font),
      sidebar_title_metrics_(px_font_get_metrics(sidebar_title_font)),
      sidebar_metrics_(px_font_get_metrics(sidebar_font)),
      find_panel_(*window, *buffer_, sidebar_font) {
    status_font_ = px_create_font("system", kStatusBarFontSize);
    status_metrics_ = px_font_get_metrics(status_font_);
    status_layout_ = prepare_retained_text(status_font_, "Line 1, Column 1");
    for (size_t i = 0; i < kSidebarLines.size(); ++i) {
        px_font_t* font = i == 0 ? sidebar_title_font_ : sidebar_font_;
        sidebar_layouts_[i] = prepare_retained_text(font, kSidebarLines[i].text);
    }
    set_body_font_size(body_font_size);
}

// The arrow over chrome, the I-beam over the document.
px_cursor_t EditorControl::calculate_cursor(vec2 pos) {
    if (pos.x < sidebar_width() + gutter_width_ || pos.y >= content_bottom() ||
        scrollbar_track().contains(pos)) {
        return PX_CURSOR_ARROW;
    }
    return PX_CURSOR_IBEAM;
}

bool EditorControl::handle_event(const px_event_t* event) {
    if (find_panel_visible_) {
        switch (find_panel_.handle_event(*event, find_panel_bounds())) {
        case FindPanel::EventResult::close:
            find_panel_visible_ = false;
            jump_scroll_to(scroll_offset_);
            return true;
        case FindPanel::EventResult::handled:
            window_->mark_dirty();
            return true;
        case FindPanel::EventResult::ignored:
            break;
        }
    }
    switch (event->type) {
    case PX_EVENT_KEY:
        if (event->pressed && event->key == static_cast<px_key>('0') &&
            (event->modifiers & ~PX_MOD_CAPS_LOCK) == PX_MOD_SUPER) {
            sidebar_visible_ = !sidebar_visible_;
            // The text area changed width, and with it how far the text scrolls sideways.
            jump_horizontal_scroll_to(horizontal_scroll_offset_);
            return true;
        }
        if (event->pressed && event->key == static_cast<px_key>('f') &&
            (event->modifiers & ~PX_MOD_CAPS_LOCK) == PX_MOD_SUPER) {
            find_panel_visible_ = true;
            window_->mark_dirty();
            return true;
        }
        if (event->pressed && event->key == static_cast<px_key>('2') &&
            (event->modifiers & ~PX_MOD_CAPS_LOCK) == PX_MOD_SUPER) {
            highlight_gutter_ = !highlight_gutter_;
            window_->mark_dirty();
            return true;
        }
        if (event->pressed && event->key == static_cast<px_key>('3') &&
            (event->modifiers & ~PX_MOD_CAPS_LOCK) == PX_MOD_SUPER) {
            palette_ = palette_ == &kDarkPalette ? &kLightPalette : &kDarkPalette;
            window_->mark_dirty();
            return true;
        }
        // Cmd-Plus arrives as '+' with Shift held on a US layout, so Shift is ignored here.
        if (event->pressed &&
            (event->modifiers & ~(PX_MOD_CAPS_LOCK | PX_MOD_SHIFT)) == PX_MOD_SUPER) {
            if (event->key == static_cast<px_key>('=') || event->key == static_cast<px_key>('+')) {
                adjust_body_font_size(1.0f);
                return true;
            }
            if (event->key == static_cast<px_key>('-')) {
                adjust_body_font_size(-1.0f);
                return true;
            }
        }
        break;
    case PX_EVENT_RESIZE:
        size_ = event->size;
        // A larger window can leave the content past the new end of either range. It rests
        // on the end, as it does when the find panel closes or the font shrinks; otherwise
        // the next scroll event would snap it there.
        if (scroll_offset_ > maximum_scroll_offset()) {
            jump_scroll_to(scroll_offset_);
        }
        if (horizontal_scroll_offset_ > maximum_horizontal_scroll_offset()) {
            jump_horizontal_scroll_to(horizontal_scroll_offset_);
        }
        break;
    case PX_EVENT_SCROLL:
        jump_scroll_to(scroll_offset_ - event->scroll_delta.y);
        jump_horizontal_scroll_to(horizontal_scroll_offset_ - event->scroll_delta.x);
        return true;
    case PX_EVENT_MOUSE_BUTTON:
        if (event->button != PX_MOUSE_LEFT) {
            break;
        }
        if (!event->pressed) {
            if (dragging_scrollbar_) {
                dragging_scrollbar_ = false;
                window_->reset_cursor();
                window_->mark_dirty();
                return true;
            }
            break;
        }
        if (scrollbar_track().contains(event->pos)) {
            const rect thumb = scrollbar_thumb();
            // On or near the thumb, the press takes hold of it where it is; further off, the
            // thumb jumps under the pointer first. Either way the drag is on from here.
            bool near_thumb = event->pos.y >= thumb.y - kThumbGrabMargin &&
                              event->pos.y <= thumb.bottom() + kThumbGrabMargin;
            if (near_thumb) {
                scrollbar_drag_offset_ = event->pos.y - thumb.y;
            } else {
                scrollbar_drag_offset_ = thumb.h * 0.5;
                scroll_thumb_to(event->pos.y);
            }
            dragging_scrollbar_ = true;
            // The arrow stays for the whole drag, wherever the pointer wanders, as in ST.
            window_->set_cursor(PX_CURSOR_ARROW);
            window_->mark_dirty();
            return true;
        }
        break;
    case PX_EVENT_MOUSE_MOTION:
        if (dragging_scrollbar_) {
            scroll_thumb_to(event->pos.y);
            return true;
        }
        break;
    case PX_EVENT_CAPTURE_LOST:
        if (dragging_scrollbar_) {
            dragging_scrollbar_ = false;
            window_->reset_cursor();
            window_->mark_dirty();
            return true;
        }
        break;
    default:
        break;
    }
    return false;
}

void EditorControl::draw(px_render_context* cx, rect bounds, const rect* dirty, int dirty_count) {
    size_ = {bounds.w, bounds.h};
    const double left = sidebar_width();
    const rect tab_strip{left, 0.0, bounds.w - left, kTabStripHeight};
    const rect document{left, tab_strip.bottom(), tab_strip.w,
                        content_bottom() - tab_strip.bottom()};

    cx->begin_rect_batch();
    cx->draw_rect(bounds, palette_->buffer_background);
    if (highlight_gutter_) {
        cx->draw_rect({left, 0.0, gutter_width_, bounds.h}, palette_->gutter_highlight);
    }
    cx->draw_rect(tab_strip, palette_->tab_strip_background);
    cx->end_rect_batch();

    if (sidebar_visible_) {
        draw_sidebar(cx);
    }
    draw_document(cx, document);
    draw_scrollbar(cx);
    if (find_panel_visible_) {
        find_panel_.draw(cx, find_panel_bounds(), *palette_);
    }
    draw_status_bar(cx);
}

void EditorControl::draw_sidebar(px_render_context* cx) {
    cx->begin_rect_batch();
    cx->draw_rect({0.0, 0.0, kSidebarWidth, size_.y}, palette_->sidebar_background);
    cx->draw_rect(
        {0.0, sidebar_row_top(kSelectedSidebarLine), kSidebarWidth, sidebar_row_height()},
        palette_->sidebar_selection);
    cx->end_rect_batch();

    if (!sidebar_title_font_ || !sidebar_font_) {
        return;
    }
    cx->begin_text_batch();
    for (size_t i = 0; i < sidebar_layouts_.size(); ++i) {
        const fcolor color = i == 0 ? palette_->sidebar_title : palette_->sidebar_text;
        px_font_t* font = i == 0 ? sidebar_title_font_ : sidebar_font_;
        const size_t level = kSidebarLines[i].indent_level;
        const double indent =
            level == 0 ? 0.0 : kSidebarIndentOffset + level * kSidebarIndentWidth;
        draw_retained_text(cx, font, {kSidebarLeftPadding + indent, sidebar_text_baseline(i)},
                           color, &sidebar_layouts_[i]);
    }
    cx->end_text_batch();
}

void EditorControl::draw_document(px_render_context* cx, rect viewport) {
    if (viewport.empty()) {
        return;
    }
    const text::Rope& rope = buffer_->text();
    const double first_baseline = kTextTop - scroll_offset_;
    // Include a row above and below the viewport for partially visible glyphs.
    const size_t first = static_cast<size_t>(
        std::max(0.0, std::floor((viewport.y - first_baseline) / line_height_) - 1));
    struct Line {
        size_t number;
        double baseline;
        std::string text;
    };
    std::vector<Line> lines;
    for (size_t i = first; i < rope.line_count(); ++i) {
        const double baseline = first_baseline + i * line_height_;
        if (baseline >= viewport.bottom() + line_height_) {
            break;
        }
        lines.push_back({i + 1, baseline, rope.line(i)});
    }

    const rect body{viewport.x + gutter_width_, viewport.y, viewport.w - gutter_width_,
                    viewport.h};
    cx->push_state(false);
    cx->restrict_clip_rect(viewport);
    cx->begin_rect_batch();
    for (const Line& line : lines) {
        if (has_non_ascii(line.text)) {
            cx->draw_rect({body.x, line.baseline - body_metrics_.ascent, body.w, line_height_},
                          palette_->line_band);
        }
    }
    cx->end_rect_batch();

    text::UnicodeFont* font = body_unicode_font_.get();
    cx->begin_text_batch();
    for (const Line& line : lines) {
        const std::string number = std::to_string(line.number);
        const double x = viewport.x + line_number_right_ - font->string_width(number);
        font->draw(cx, {x, line.baseline}, number, palette_->line_number, false, {}, false, 0.0f,
                   0.0f);
    }
    cx->end_text_batch();

    cx->restrict_clip_rect(body);
    const double text_x = body.x + kMargin - horizontal_scroll_offset_;
    cx->begin_text_batch();
    for (const Line& line : lines) {
        draw_highlighted_line(cx, font, {text_x, line.baseline}, line.text, *palette_);
    }
    cx->end_text_batch();
    cx->pop_state();
}

void EditorControl::draw_scrollbar(px_render_context* cx) {
    cx->begin_rect_batch();
    cx->draw_rect(scrollbar_track(), palette_->scrollbar_track);
    cx->draw_rect(scrollbar_thumb(), dragging_scrollbar_ ? palette_->scrollbar_thumb_dragging
                                                         : palette_->scrollbar_thumb);
    cx->end_rect_batch();
}

// Where the document ends: the top of the status bar, or of the find panel when it is showing.
double EditorControl::content_bottom() const {
    return size_.y - kStatusBarHeight - (find_panel_visible_ ? FindPanel::kHeight : 0.0);
}

rect EditorControl::find_panel_bounds() const {
    return {0.0, content_bottom(), size_.x, FindPanel::kHeight};
}

// Changes the body font, which the gutter shares, and has the view lay the document out in it.
void EditorControl::set_body_font_size(float size) {
    size = std::clamp(size, kMinimumFontSize, kMaximumFontSize);
    if (body_font_ && size == body_font_size_) {
        return;
    }
    body_font_size_ = size;
    body_font_ = px_create_font(kBodyFontFamily, size);
    body_metrics_ = px_font_get_metrics(body_font_);
    line_height_ = body_metrics_.line_height;
    auto unicode_font = std::make_unique<text::px_unicode_font>(body_font_);
    if (view_) {
        view_->set_font(unicode_font.get());
    } else {
        view_ = std::make_unique<text::TextBufferView>(buffer_, unicode_font.get());
    }
    // The old font goes only now that the view has let go of it.
    body_unicode_font_ = std::move(unicode_font);
    int digits = std::max(kMinimumLineNumberDigits, digit_count(buffer_->text().line_count()));
    double zero_advance = body_unicode_font_->measure(U'0');
    line_number_right_ =
        kGutterMiniDiffWidth + std::ceil(kGutterLeftPadding + digits * zero_advance);
    gutter_width_ = line_number_right_ + kGutterNumberPadding + kGutterMiniDiffWidth +
                    kGutterMargin + kGutterFoldButtonWidth;
    find_panel_.set_query_font(body_font_);
}

void EditorControl::adjust_body_font_size(float delta) {
    double previous_line_height = line_height_;
    set_body_font_size(body_font_size_ + delta);
    // Keep the same line at the top of the document, whichever view is showing.
    jump_scroll_to(scroll_offset_ * line_height_ / previous_line_height);
    // The lines changed width with the font, and with them how far the text scrolls sideways.
    jump_horizontal_scroll_to(horizontal_scroll_offset_);
}

void EditorControl::draw_status_bar(px_render_context* cx) {
    const vec2 size = size_;
    const rect bar{0.0, size.y - kStatusBarHeight, size.x, kStatusBarHeight};
    cx->begin_rect_batch();
    cx->draw_rect(bar, palette_->status_bar_background);
    cx->end_rect_batch();

    const double baseline =
        bar.y + (bar.h - status_metrics_.line_height) * 0.5 + status_metrics_.ascent;
    cx->begin_text_batch();
    draw_retained_text(cx, status_font_, vec2{kStatusBarPadding, baseline},
                       palette_->status_bar_text, &status_layout_);
    cx->end_text_batch();
}

double EditorControl::sidebar_width() const { return sidebar_visible_ ? kSidebarWidth : 0.0; }

double EditorControl::sidebar_row_height() const {
    return kSidebarRowTopPadding + sidebar_title_metrics_.line_height + kSidebarRowBottomPadding;
}

double EditorControl::sidebar_row_top(size_t index) const {
    return kSidebarTopPadding + index * sidebar_row_height();
}

double EditorControl::sidebar_text_baseline(size_t index) const {
    const px_font_metrics& metrics = index == 0 ? sidebar_title_metrics_ : sidebar_metrics_;
    return sidebar_row_top(index) + kSidebarRowTopPadding +
           (sidebar_title_metrics_.line_height - metrics.line_height) * 0.5 + metrics.ascent;
}

// From the top of the first line's box, which sits `ascent` above its baseline at kTextTop,
// to the bottom of the last line's, so the last line ends flush with the viewport when
// scrolled to the end.
double EditorControl::document_height() const {
    return kTextTop - body_metrics_.ascent + buffer_->text().line_count() * line_height_;
}

double EditorControl::maximum_scroll_offset() const {
    return std::max(0.0, document_height() - content_bottom());
}

// How far the text scrolls sideways: until the end of the widest line, which the view's
// layout knows, reaches the vertical scroll bar.
double EditorControl::maximum_horizontal_scroll_offset() const {
    double text_area_width =
        scrollbar_track().x - kScrollbarMargin - sidebar_width() - gutter_width_;
    return std::max(0.0, kMargin + view_->layout().width() - text_area_width);
}

rect EditorControl::scrollbar_track() const {
    const vec2 size = size_;
    return rect{size.x - kScrollbarMargin - kScrollbarWidth, kScrollbarTop, kScrollbarWidth,
                std::max(0.0, content_bottom() - kScrollbarTop - kScrollbarMargin)};
}

rect EditorControl::scrollbar_thumb() const {
    const rect track = scrollbar_track();
    const double viewport_height = content_bottom();
    const double thumb_height = std::min(
        track.h, std::max(kMinimumThumbHeight, track.h * viewport_height / document_height()));
    const double travel = track.h - thumb_height;
    const double maximum_offset = maximum_scroll_offset();
    const double progress = maximum_offset > 0.0 ? scroll_offset_ / maximum_offset : 0.0;
    return rect{track.x, track.y + travel * progress, track.w, thumb_height};
}

void EditorControl::jump_scroll_to(double offset) {
    scroll_offset_ = std::clamp(offset, 0.0, maximum_scroll_offset());
    window_->mark_dirty();
}

void EditorControl::jump_horizontal_scroll_to(double offset) {
    horizontal_scroll_offset_ = std::clamp(offset, 0.0, maximum_horizontal_scroll_offset());
    window_->mark_dirty();
}

// The offset the thumb asks for with the pointer at `pointer_y`, or false when the thumb
// fills the track and cannot move.
bool EditorControl::thumb_target(double pointer_y, double* offset) const {
    rect track = scrollbar_track();
    rect thumb = scrollbar_thumb();
    double travel = track.h - thumb.h;
    if (travel <= 0.0) {
        return false;
    }
    double thumb_y =
        std::clamp(pointer_y - scrollbar_drag_offset_, track.y, track.bottom() - thumb.h);
    *offset = (thumb_y - track.y) / travel * maximum_scroll_offset();
    return true;
}

// A click in the track or a drag of the thumb: the thumb jumps under the pointer.
void EditorControl::scroll_thumb_to(double pointer_y) {
    double offset = 0.0;
    if (thumb_target(pointer_y, &offset)) {
        jump_scroll_to(offset);
    }
}

}  // namespace editor
