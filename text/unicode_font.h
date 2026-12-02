#pragma once

#include "base/color.h"
#include "base/geometry.h"

#include <string_view>

class px_render_context;

namespace text {

// The font as the text code sees it: what a view measures and draws its text with. It is an
// interface so that a layout depends on no font library, and so that a test can measure with a
// font whose widths it knows.
//
// It follows Sublime's UnicodeFont, with UTF-8 text where that has UTF-32.
class UnicodeFont {
public:
    virtual ~UnicodeFont() = default;

    virtual float em_width() = 0;
    virtual bool is_monospace() = 0;
    // How far a line reaches above its baseline and below it. Both are positive.
    virtual float ascent() = 0;
    virtual float descent() = 0;
    // The distance from one line's baseline to the next: the height of a row of text.
    virtual float height() = 0;

    // The width of the text in pixels, as this font draws it.
    virtual float string_width(std::string_view utf8) = 0;
    // One code point's advance.
    virtual float measure(char32_t code_point) = 0;
    // The bounds of the code point's ink, relative to where it sits on the baseline, with y
    // growing downward. Empty for a code point that does not draw as a single glyph.
    virtual rect extents(char32_t code_point) = 0;

    // Draws the text with the start of its baseline at `position`. With `draw_spaces`, each
    // space is drawn as a mark in `space_color`. With `clip`, only what lies between the two x
    // positions is drawn.
    virtual void draw(px_render_context* context,
                      vec2 position,
                      std::string_view utf8,
                      color value,
                      bool draw_spaces,
                      color space_color,
                      bool clip,
                      float clip_start,
                      float clip_end) = 0;

    // From Sublime's interface, where every font leaves both empty. What the bool means was not
    // recovered.
    virtual void begin(bool) = 0;
    virtual void end() = 0;
};

}  // namespace text
