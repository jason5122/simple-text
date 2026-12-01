#pragma once

#include "text/rope.h"
#include "text/sum_tree.h"

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace text {

class UnicodeFont;

// What TextLayout keeps for each line, and what its tree adds up over a run of lines. They sit
// outside the class because a nested type with default member initializers cannot be a template
// argument until its enclosing class is complete.
struct WidthSummary {
    size_t lines = 0;
    float widest = 0;
    bool operator==(const WidthSummary&) const = default;
    friend WidthSummary operator+(const WidthSummary& a, const WidthSummary& b) {
        return {a.lines + b.lines, std::max(a.widest, b.widest)};
    }
};
struct LineWidth {
    float width = 0;
    WidthSummary summary() const { return {1, width}; }
};

// One layout of a text in one font: the pixel width of every line, with the widest read off a
// tree, which is what a horizontal scroll bar's extent needs. It holds only what can be computed
// again from the text and the font, so a view that changes its font throws its layout away and
// makes another.
class TextLayout {
public:
    // The font is not owned and must outlive the layout.
    TextLayout(const Rope& text, UnicodeFont* font);

    // Brings the layout up to date after an edit turned `old_count` lines of the text, from line
    // `first`, into `new_count` lines. Only those lines are measured.
    void lines_replaced(const Rope& text, size_t first, size_t old_count, size_t new_count);

    float width() const { return lines_.summary().widest; }  // The widest line's.
    size_t widest_line() const;
    float line_width(size_t line) const;

private:
    using Lines = SumTree<LineWidth, 16>;

    Lines::iterator at(size_t line) const;
    float measure(std::string_view line);

    UnicodeFont* font_;
    Lines lines_;
};

}  // namespace text
