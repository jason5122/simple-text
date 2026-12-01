#include "experiments/editor/palette.h"

#include "experiments/editor/syntax_highlighter.h"

namespace editor {

// Colours. The light values are Sublime's; the dark palette sits beside it, field for field, so
// either can be edited in place. Cmd-3 switches between them, as between Sublime's Default and
// Default Dark themes.
const Palette kLightPalette{
    .buffer_background = fcolor{1.0f, 1.0f, 1.0f, 1.0f},
    // Sublime's sidebar background, (235, 237, 239); its "FOLDERS" heading, (128, 128, 128), and
    // the rows beneath it, (51, 51, 51).
    .sidebar_background = fcolor{235.0f / 255.0f, 237.0f / 255.0f, 239.0f / 255.0f, 1.0f},
    .sidebar_selection = fcolor{224.0f / 255.0f, 227.0f / 255.0f, 230.0f / 255.0f, 1.0f},
    .sidebar_title = fcolor{128.0f / 255.0f, 128.0f / 255.0f, 128.0f / 255.0f, 1.0f},
    .sidebar_text = fcolor{51.0f / 255.0f, 51.0f / 255.0f, 51.0f / 255.0f, 1.0f},
    // Sublime's tab strip, (189, 190, 190), and its find panel and status bar, (199, 203, 209),
    // with the status bar's text at (64, 64, 64).
    .tab_strip_background = fcolor{189.0f / 255.0f, 190.0f / 255.0f, 190.0f / 255.0f, 1.0f},
    .find_panel_background = fcolor{199.0f / 255.0f, 203.0f / 255.0f, 209.0f / 255.0f, 1.0f},
    .find_input_background = fcolor{1.0f, 1.0f, 1.0f, 1.0f},
    .find_button_background = fcolor{0.985f, 0.985f, 0.99f, 1.0f},
    .find_toggle_on_background = fcolor{0.80f, 0.86f, 0.96f, 1.0f},
    .find_label = fcolor{0.22f, 0.23f, 0.26f, 1.0f},
    .find_muted = fcolor{0.50f, 0.52f, 0.56f, 1.0f},
    .status_bar_background = fcolor{199.0f / 255.0f, 203.0f / 255.0f, 209.0f / 255.0f, 1.0f},
    .status_bar_text = fcolor{64.0f / 255.0f, 64.0f / 255.0f, 64.0f / 255.0f, 1.0f},
    .line_number = fcolor{152.0f / 255.0f, 152.0f / 255.0f, 152.0f / 255.0f, 1.0f},
    .line_band = fcolor{0.86f, 0.91f, 0.98f, 0.45f},
    .gutter_highlight = fcolor{0.85f, 0.85f, 0.85f, 1.0f},
    .scrollbar_track = fcolor{235.0f / 255.0f, 236.0f / 255.0f, 236.0f / 255.0f, 1.0f},
    .scrollbar_thumb = fcolor{203.0f / 255.0f, 204.0f / 255.0f, 204.0f / 255.0f, 1.0f},
    .scrollbar_thumb_dragging = fcolor{140.0f / 255.0f, 141.0f / 255.0f, 141.0f / 255.0f, 1.0f},
    .plain_text = fcolor{0.23f, 0.24f, 0.27f, 1.0f},
    .keyword_text = fcolor{0.50f, 0.22f, 0.68f, 1.0f},
    .type_text = fcolor{0.10f, 0.40f, 0.67f, 1.0f},
    .function_text = fcolor{0.13f, 0.46f, 0.55f, 1.0f},
    .string_text = fcolor{0.72f, 0.28f, 0.19f, 1.0f},
    .number_text = fcolor{0.76f, 0.38f, 0.08f, 1.0f},
    .comment_text = fcolor{0.36f, 0.48f, 0.37f, 1.0f},
};

const Palette kDarkPalette{
    .buffer_background = fcolor{48.0f / 255.0f, 56.0f / 255.0f, 65.0f / 255.0f, 1.0f},
    .sidebar_background = fcolor{34.0f / 255.0f, 38.0f / 255.0f, 42.0f / 255.0f, 1.0f},
    .sidebar_selection = fcolor{41.0f / 255.0f, 45.0f / 255.0f, 50.0f / 255.0f, 1.0f},
    .sidebar_title = fcolor{230.0f / 255.0f, 230.0f / 255.0f, 230.0f / 255.0f, 1.0f},
    .sidebar_text = fcolor{204.0f / 255.0f, 204.0f / 255.0f, 204.0f / 255.0f, 1.0f},
    .tab_strip_background = fcolor{79.0f / 255.0f, 86.0f / 255.0f, 94.0f / 255.0f, 1.0f},
    .find_panel_background = fcolor{0.16f, 0.175f, 0.205f, 1.0f},
    .find_input_background = fcolor{0.075f, 0.082f, 0.098f, 1.0f},
    .find_button_background = fcolor{0.21f, 0.23f, 0.27f, 1.0f},
    .find_toggle_on_background = fcolor{0.25f, 0.40f, 0.60f, 1.0f},
    .find_label = fcolor{0.80f, 0.83f, 0.88f, 1.0f},
    .find_muted = fcolor{0.52f, 0.55f, 0.62f, 1.0f},
    .status_bar_background = fcolor{46.0f / 255.0f, 50.0f / 255.0f, 56.0f / 255.0f, 1.0f},
    .status_bar_text = fcolor{217.0f / 255.0f, 217.0f / 255.0f, 217.0f / 255.0f, 1.0f},
    .line_number = fcolor{132.0f / 255.0f, 139.0f / 255.0f, 149.0f / 255.0f, 1.0f},
    .line_band = fcolor{0.105f, 0.135f, 0.185f, 0.32f},
    .gutter_highlight = fcolor{0.16f, 0.175f, 0.205f, 1.0f},
    .scrollbar_track = fcolor{67.0f / 255.0f, 75.0f / 255.0f, 83.0f / 255.0f, 1.0f},
    .scrollbar_thumb = fcolor{105.0f / 255.0f, 112.0f / 255.0f, 118.0f / 255.0f, 1.0f},
    .scrollbar_thumb_dragging = fcolor{180.0f / 255.0f, 183.0f / 255.0f, 187.0f / 255.0f, 1.0f},
    .plain_text = fcolor{0.78f, 0.80f, 0.86f, 1.0f},
    .keyword_text = fcolor{0.72f, 0.52f, 0.91f, 1.0f},
    .type_text = fcolor{0.48f, 0.72f, 0.96f, 1.0f},
    .function_text = fcolor{0.42f, 0.78f, 0.82f, 1.0f},
    .string_text = fcolor{0.91f, 0.58f, 0.36f, 1.0f},
    .number_text = fcolor{0.93f, 0.68f, 0.40f, 1.0f},
    .comment_text = fcolor{0.50f, 0.75f, 0.58f, 1.0f},
};

fcolor token_color(const Palette& palette, Token token) {
    switch (token) {
    case Token::keyword:
        return palette.keyword_text;
    case Token::type:
        return palette.type_text;
    case Token::function:
        return palette.function_text;
    case Token::string:
        return palette.string_text;
    case Token::number:
        return palette.number_text;
    case Token::comment:
        return palette.comment_text;
    case Token::plain:
        break;
    }
    return palette.plain_text;
}

}  // namespace editor
