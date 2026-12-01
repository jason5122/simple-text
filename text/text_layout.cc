#include "text/text_layout.h"

#include "text/unicode_font.h"

#include <cmath>
#include <cstddef>
#include <string_view>
#include <vector>

namespace text {

TextLayout::TextLayout(const Rope& text, UnicodeFont* font) : font_{font} {
    // A real layout would walk the rope's chunks once rather than seek for every line.
    lines_replaced(text, 0, 0, text.line_count());
}

void TextLayout::lines_replaced(const Rope& text,
                                size_t first,
                                size_t old_count,
                                size_t new_count) {
    Lines::iterator it = at(first);
    for (size_t i = 0; i < old_count; i++) it = lines_.erase(it);
    std::vector<LineWidth> fresh;
    for (size_t line = first; line < first + new_count; line++) {
        fresh.push_back({measure(text.line(line))});
    }
    lines_.insert(it, fresh.begin(), fresh.end());
}

// The first line at which the running maximum reaches the whole text's: a seek, not a scan.
size_t TextLayout::widest_line() const {
    float widest = width();
    return lines_.seek([widest](const WidthSummary& s) { return s.widest >= widest; })
        .start()
        .lines;
}

float TextLayout::line_width(size_t line) const { return at(line)->width; }

TextLayout::Lines::iterator TextLayout::at(size_t line) const {
    return lines_.seek([line](const WidthSummary& s) { return s.lines > line; });
}

// The width of one line: the font's measure of each stretch between tabs, with each tab ending
// at the next tab stop, four spaces apart here. A tab's width depends on the width before it,
// which is why a line is measured whole, from its start.
float TextLayout::measure(std::string_view line) {
    float tab = 4 * font_->measure(U' ');
    float width = 0;
    while (true) {
        size_t end = line.find('\t');
        width += font_->string_width(line.substr(0, end));
        if (end == std::string_view::npos) return width;
        width = (std::floor(width / tab) + 1) * tab;
        line.remove_prefix(end + 1);
    }
}

}  // namespace text
