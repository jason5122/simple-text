#pragma once

#include "base/color.h"

namespace editor {

enum class Token;

struct Palette {
    fcolor buffer_background;
    fcolor sidebar_background;
    fcolor sidebar_selection;
    fcolor sidebar_title;
    fcolor sidebar_text;
    fcolor tab_strip_background;
    fcolor find_panel_background;
    fcolor find_input_background;
    fcolor find_button_background;
    fcolor find_toggle_on_background;
    fcolor find_label;
    fcolor find_muted;
    fcolor status_bar_background;
    fcolor status_bar_text;
    fcolor line_number;
    // Rows whose text needs a fallback font (the emoji line) get this band, sized from the body
    // font's metrics exactly as Sublime sizes a line, so the glyphs can be checked against the
    // row.
    fcolor line_band;
    // Cmd-2 paints the gutter in this so its extent shows against the sidebar and buffer.
    fcolor gutter_highlight;
    fcolor scrollbar_track;
    fcolor scrollbar_thumb;
    fcolor scrollbar_thumb_dragging;
    // Syntax.
    fcolor plain_text;
    fcolor keyword_text;
    fcolor type_text;
    fcolor function_text;
    fcolor string_text;
    fcolor number_text;
    fcolor comment_text;
};

extern const Palette kLightPalette;
extern const Palette kDarkPalette;
fcolor token_color(const Palette& palette, Token token);

}  // namespace editor
