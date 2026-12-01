#include "experiments/editor/find_panel.h"

#include "experiments/editor/palette.h"
#include "ui/window.h"

#include <algorithm>

namespace editor {

struct FindPanel::Layout {
    rect close;
    std::array<rect, kToggleLabels.size()> toggles;
    rect input;
    std::array<rect, kButtonLabels.size()> buttons;
};

namespace {

constexpr double kFindPanelPadding = 8.0;
constexpr double kFindItemHeight = 24.0;
constexpr double kFindItemGap = 6.0;
constexpr double kFindToggleWidth = 28.0;
constexpr double kFindButtonPadding = 12.0;
constexpr double kFindTextInset = 7.0;

// Centers a prepared label in a box.
void draw_centered(px_render_context* context,
                   px_font_t* font,
                   const px_font_metrics& metrics,
                   rect box,
                   fcolor color,
                   retained_text* text) {
    const double x = box.x + (box.w - text->advance) * 0.5;
    const double baseline = box.y + (box.h - metrics.line_height) * 0.5 + metrics.ascent;
    draw_retained_text(context, font, vec2{x, baseline}, color, text);
}

}  // namespace

FindPanel::FindPanel(window& window, text::TextBuffer& buffer, px_font_t* label_font)
    : window_(window), buffer_(buffer), label_font_(label_font) {
    grapheme_shaper* ui_shaper = grapheme_shaper::instance(label_font_);
    close_layout_ = prepare_retained_text(ui_shaper, "×");
    for (size_t i = 0; i < kToggleLabels.size(); ++i) {
        toggle_layouts_[i] = prepare_retained_text(ui_shaper, kToggleLabels[i]);
    }
    for (size_t i = 0; i < kButtonLabels.size(); ++i) {
        button_layouts_[i] = prepare_retained_text(ui_shaper, kButtonLabels[i]);
    }
    buffer_.addTextChangedCallback(this, [this](const std::vector<text::text_change>&) {
        if (!query_.empty()) {
            update_match_count();
            window_.mark_dirty();
        }
    });
}

FindPanel::~FindPanel() { buffer_.clearCallbacksByTag(this); }

void FindPanel::set_query_font(px_font_t* font) {
    query_font_ = font;
    update_query_layout();
}

void FindPanel::update_query_layout() {
    query_layout_ = query_.empty()
                        ? retained_text{}
                        : prepare_retained_text(grapheme_shaper::instance(query_font_), query_);
}

void FindPanel::update_match_count() {
    if (query_.empty()) {
        count_layout_ = {};
        return;
    }

    size_t count = 0;
    const text::Rope& rope = buffer_.text();
    for (size_t i = 0; i < rope.line_count(); ++i) {
        const std::string line = rope.line(i);
        for (size_t at = line.find(query_); at != std::string::npos;
             at = line.find(query_, at + query_.size())) {
            ++count;
        }
    }
    count_layout_ =
        prepare_retained_text(grapheme_shaper::instance(label_font_),
                              std::to_string(count) + (count == 1 ? " match" : " matches"));
}

FindPanel::Layout FindPanel::layout_for(rect bounds) const {
    Layout layout;
    const double y = bounds.y + (bounds.h - kFindItemHeight) * 0.5;

    double x = bounds.x + kFindPanelPadding;
    layout.close = rect{x, y, kFindItemHeight, kFindItemHeight};
    x += kFindItemHeight + kFindItemGap;
    for (rect& toggle : layout.toggles) {
        toggle = rect{x, y, kFindToggleWidth, kFindItemHeight};
        x += kFindToggleWidth + kFindItemGap;
    }

    // The buttons hug the right edge but read left to right.
    double right = bounds.right() - kFindPanelPadding;
    for (size_t i = layout.buttons.size(); i-- > 0;) {
        const double w = button_layouts_[i].advance + 2.0 * kFindButtonPadding;
        layout.buttons[i] = rect{right - w, y, w, kFindItemHeight};
        right -= w + kFindItemGap;
    }

    layout.input = rect{x, y, std::max(0.0, right - x), kFindItemHeight};
    return layout;
}

FindPanel::EventResult FindPanel::handle_event(const px_event_t& event, rect bounds) {
    switch (event.type) {
    case PX_EVENT_KEY: {
        if (!event.pressed) {
            return EventResult::ignored;
        }
        if (event.key == PX_KEY_ESCAPE) {
            return EventResult::close;
        }
        if (event.key != PX_KEY_BACKSPACE || query_.empty()) {
            return EventResult::ignored;
        }
        // Erase the final UTF-8 code point, including all its continuation bytes.
        size_t start = query_.size() - 1;
        while (start > 0 && (static_cast<unsigned char>(query_[start]) & 0xC0) == 0x80) {
            --start;
        }
        query_.erase(start);
        break;
    }
    case PX_EVENT_CHARACTER:
        if (event.text[0] == '\0' || (event.modifiers & (PX_MOD_SUPER | PX_MOD_CONTROL)) != 0) {
            return EventResult::ignored;
        }
        query_ += event.text;
        break;
    case PX_EVENT_MOUSE_BUTTON: {
        if (!event.pressed || event.button != PX_MOUSE_LEFT || !bounds.contains(event.pos)) {
            return EventResult::ignored;
        }
        const Layout layout = layout_for(bounds);
        if (layout.close.contains(event.pos)) {
            return EventResult::close;
        }
        for (size_t i = 0; i < layout.toggles.size(); ++i) {
            if (layout.toggles[i].contains(event.pos)) {
                toggle_on_[i] = !toggle_on_[i];
            }
        }
        return EventResult::handled;
    }
    default:
        return EventResult::ignored;
    }

    update_query_layout();
    update_match_count();
    return EventResult::handled;
}

void FindPanel::draw(px_render_context* context, rect bounds, const Palette& palette) {
    const Layout layout = layout_for(bounds);
    const px_font_metrics label_metrics = px_font_get_metrics(label_font_);

    context->begin_rect_batch();
    context->draw_rect(bounds, palette.find_panel_background);
    for (size_t i = 0; i < layout.toggles.size(); ++i) {
        context->draw_rect(layout.toggles[i], toggle_on_[i] ? palette.find_toggle_on_background
                                                            : palette.find_button_background);
    }
    context->draw_rect(layout.input, palette.find_input_background);
    for (const rect& button : layout.buttons) {
        context->draw_rect(button, palette.find_button_background);
    }
    const double caret_x = layout.input.x + kFindTextInset + query_layout_.advance;
    context->draw_rect(rect{caret_x, layout.input.y + 5.0, 1.0, kFindItemHeight - 10.0},
                       palette.find_label);
    context->end_rect_batch();

    context->begin_text_batch();
    draw_centered(context, label_font_, label_metrics, layout.close, palette.find_muted,
                  &close_layout_);
    for (size_t i = 0; i < layout.toggles.size(); ++i) {
        draw_centered(context, label_font_, label_metrics, layout.toggles[i], palette.find_label,
                      &toggle_layouts_[i]);
    }
    for (size_t i = 0; i < layout.buttons.size(); ++i) {
        draw_centered(context, label_font_, label_metrics, layout.buttons[i], palette.find_label,
                      &button_layouts_[i]);
    }
    if (!query_.empty()) {
        const px_font_metrics query_metrics = px_font_get_metrics(query_font_);
        const double baseline = layout.input.y +
                                (kFindItemHeight - query_metrics.line_height) * 0.5 +
                                query_metrics.ascent;
        draw_retained_text(context, query_font_, vec2{layout.input.x + kFindTextInset, baseline},
                           palette.find_label, &query_layout_);
        const double count_baseline = layout.input.y +
                                      (kFindItemHeight - label_metrics.line_height) * 0.5 +
                                      label_metrics.ascent;
        draw_retained_text(
            context, label_font_,
            vec2{layout.input.right() - kFindTextInset - count_layout_.advance, count_baseline},
            palette.find_muted, &count_layout_);
    }
    context->end_text_batch();
}

}  // namespace editor
