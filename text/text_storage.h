#pragma once

#include "base/geometry.h"
#include "text/rope.h"

#include <cstddef>
#include <list>
#include <string_view>

namespace text {

class UnicodeFont;

// Each view registers its font here. Its measurements live beside the chunks
// and child summaries in the rope. Edits invalidate them and queries refill them.
class TextStorage {
    struct Layout {
        size_t index;
        UnicodeFont* font;
        double tab_width;
        double line_height;
    };

public:
    using LayoutHandle = std::list<Layout>::const_iterator;

    explicit TextStorage(std::string_view text) : rope_{text} {}

    const Rope& text() const { return rope_; }
    void insert(size_t offset, std::string_view text) { rope_.insert(offset, text); }
    void erase(size_t from, size_t to) { rope_.erase(from, to); }

    // The font must outlive its layout. Measurements are allocated on first use.
    LayoutHandle add_layout(UnicodeFont* font);
    // Takes the layout's values out of every node. The handle is dead afterwards; the others
    // stay good.
    void remove_layout(LayoutHandle layout);

    // The width of the widest line and the height of all the lines: the extents of a view's
    // scroll bars.
    double width(LayoutHandle layout);
    double height(LayoutHandle layout) const;
    // Where the layout puts the text at byte `offset`, in pixels from the top left of the first
    // line: the pen's x there, and the top of its line. An offset past the end is the end.
    vec2 offset_to_layout(LayoutHandle layout, size_t offset);
    // The offset of the code point boundary nearest to such a position, on the line the
    // position is over. A position above the text is on the first line, one below it on the
    // last, and one left or right of a line is at that end of it.
    size_t layout_to_offset(LayoutHandle layout, vec2 position);

private:
    Rope rope_;
    std::list<Layout> layouts_;  // Handles stay valid when other views close.

    static ChunkLayout measure_node(const Rope::Chunks::Node& node,
                                    const Layout& layout,
                                    double entry_x);
};

}  // namespace text
