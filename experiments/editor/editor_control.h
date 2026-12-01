#pragma once

#include "experiments/editor/find_panel.h"
#include "experiments/editor/palette.h"
#include "text/px_unicode_font.h"
#include "text/retained_text.h"
#include "text/text_buffer_view.h"
#include "ui/window.h"

#include <array>
#include <cstddef>
#include <memory>
#include <string_view>

namespace editor {

class EditorControl final : public control {
public:
    EditorControl(window* window,
                  std::shared_ptr<text::TextBuffer> buffer,
                  px_font_t* sidebar_title_font,
                  px_font_t* sidebar_font,
                  float body_font_size);

    px_cursor_t calculate_cursor(vec2 pos) override;
    bool handle_event(const px_event_t* event) override;
    void draw(px_render_context* cx, rect bounds, const rect* dirty, int dirty_count) override;

private:
    struct SidebarLine {
        std::string_view text;
        size_t indent_level = 0;
    };

    static constexpr std::array kSidebarLines{
        SidebarLine{"FOLDERS", 0},
        SidebarLine{"User", 1},
        SidebarLine{"temp1", 2},
        SidebarLine{"temp2", 3},
        SidebarLine{"temp3", 4},
        SidebarLine{"ffi", 3},
        SidebarLine{"سلام", 3},
        SidebarLine{"buffer_demo.py", 2},
        SidebarLine{"Default.sublime-commands", 2},
        SidebarLine{"Default.sublime-theme", 2},
        SidebarLine{"Preferences.sublime-settings", 2},
        SidebarLine{"rasterizer_loop.py", 2},
        SidebarLine{"rasterizer_render.py", 2},
    };

    double content_bottom() const;
    rect find_panel_bounds() const;
    void set_body_font_size(float size);
    void adjust_body_font_size(float delta);
    void draw_sidebar(px_render_context* cx);
    void draw_document(px_render_context* cx, rect viewport);
    void draw_scrollbar(px_render_context* cx);
    void draw_status_bar(px_render_context* cx);
    double sidebar_width() const;
    double sidebar_row_height() const;
    double sidebar_row_top(size_t index) const;
    double sidebar_text_baseline(size_t index) const;
    double document_height() const;
    double maximum_scroll_offset() const;
    double maximum_horizontal_scroll_offset() const;
    rect scrollbar_track() const;
    rect scrollbar_thumb() const;
    void jump_scroll_to(double offset);
    void jump_horizontal_scroll_to(double offset);
    bool thumb_target(double pointer_y, double* offset) const;
    void scroll_thumb_to(double pointer_y);

    window* window_ = nullptr;
    std::shared_ptr<text::TextBuffer> buffer_;
    px_font_t* body_font_ = nullptr;
    // The body font as the view measures and draws with it. The view points at it, so it is
    // declared first and outlives the view.
    std::unique_ptr<text::px_unicode_font> body_unicode_font_;
    std::unique_ptr<text::TextBufferView> view_;
    float body_font_size_ = 0.0f;
    px_font_t* sidebar_title_font_ = nullptr;
    px_font_t* sidebar_font_ = nullptr;
    px_font_t* status_font_ = nullptr;
    double line_height_ = 0.0;
    // Both measured from the gutter's left edge: where the line numbers end, and where the
    // text area begins.
    double line_number_right_ = 0.0;
    double gutter_width_ = 0.0;
    px_font_metrics body_metrics_;
    px_font_metrics sidebar_title_metrics_;
    px_font_metrics sidebar_metrics_;
    px_font_metrics status_metrics_;
    double scroll_offset_ = 0.0;
    double horizontal_scroll_offset_ = 0.0;
    bool sidebar_visible_ = true;
    FindPanel find_panel_;
    bool find_panel_visible_ = false;
    bool highlight_gutter_ = false;
    const Palette* palette_ = &kDarkPalette;
    // The editor's area, kept from the resize events and the bounds it paints with.
    vec2 size_;
    retained_text status_layout_;
    bool dragging_scrollbar_ = false;
    double scrollbar_drag_offset_ = 0.0;
    std::array<retained_text, kSidebarLines.size()> sidebar_layouts_;
};

}  // namespace editor
