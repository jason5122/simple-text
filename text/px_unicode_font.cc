#include "text/px_unicode_font.h"

#include "base/unicode.h"
#include "fx/fx.h"
#include "px/px_font_internal.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace text {

px_unicode_font::px_unicode_font(px_font_t* font, uint32_t flags)
    : font_{font}, metrics_{px_font_get_metrics(font)}, shaper_{font, flags} {}

float px_unicode_font::em_width() { return px_font_em_width(font_); }

bool px_unicode_font::is_monospace() { return px_font_is_monospace(font_); }

float px_unicode_font::ascent() { return metrics_.ascent; }

float px_unicode_font::descent() { return metrics_.descent; }

float px_unicode_font::height() { return metrics_.line_height; }

float px_unicode_font::string_width(std::string_view utf8) { return shaper_.measure_string(utf8); }

float px_unicode_font::measure(char32_t code_point) { return shaper_.measure_glyph(code_point); }

rect px_unicode_font::extents(char32_t code_point) {
    auto [entry, is_new] = extents_.try_emplace(code_point);
    if (is_new) {
        fx_layout* layout = shaper_.find_layout(code_point);
        if (layout && layout->glyphs.size() == 1) {
            // The glyph as it is rasterized at a scale of one, so that its bounds are in the
            // same pixels as the advances.
            const fx_glyph_cache::glyph_phase& glyph =
                font_->glyph_cache(1.0f).lookup_glyph_data(layout->glyphs.front().id).phase_at(0);
            entry->second = rect{
                static_cast<double>(glyph.bearing_x),
                static_cast<double>(glyph.bearing_y),
                static_cast<double>(glyph.width),
                static_cast<double>(glyph.height),
            };
        }
    }
    return entry->second;
}

void px_unicode_font::draw(px_render_context* context,
                           vec2 position,
                           std::string_view utf8,
                           color value,
                           bool draw_spaces,
                           color space_color,
                           bool clip,
                           float clip_start,
                           float clip_end) {
    // The shaper marks spaces and clips only for UTF-32 text.
    std::u32string utf32 = base::utf8_to_utf32(utf8);
    shaper_.draw_string(context, position.x, position.y, value, utf32, draw_spaces, space_color,
                        clip, clip_start, clip_end);
}

}  // namespace text
