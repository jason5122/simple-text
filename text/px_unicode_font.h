#pragma once

#include "base/color.h"
#include "base/geometry.h"
#include "px/px.h"
#include "text/grapheme_shaper.h"
#include "text/unicode_font.h"

#include <cstdint>
#include <string_view>
#include <unordered_map>

namespace text {

// The real font: a platform font and a grapheme_shaper of its own, which measuring and drawing
// forward to.
//
// The shaper belongs to this font rather than being the one grapheme_shaper::instance() shares,
// because its flags decide which characters are drawn as labels, and so how wide they are. A
// view that turns those on needs the same flags where it measures as where it draws.
class px_unicode_font final : public UnicodeFont {
public:
    explicit px_unicode_font(px_font_t* font, uint32_t flags = 0);

    float em_width() override;
    bool is_monospace() override;
    float ascent() override;
    float descent() override;
    float height() override;
    float string_width(std::string_view utf8) override;
    float measure(char32_t code_point) override;
    rect extents(char32_t code_point) override;
    void draw(px_render_context* context,
              vec2 position,
              std::string_view utf8,
              color value,
              bool draw_spaces,
              color space_color,
              bool clip,
              float clip_start,
              float clip_end) override;
    void begin(bool) override {}
    void end() override {}

private:
    px_font_t* font_;
    px_font_metrics metrics_;
    // Finding a glyph's bounds rasterizes it, so each code point's are kept.
    std::unordered_map<char32_t, rect> extents_;
    grapheme_shaper shaper_;
};

}  // namespace text
