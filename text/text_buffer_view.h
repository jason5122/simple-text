#pragma once

#include "base/geometry.h"
#include "text/text_buffer.h"
#include "text/text_storage.h"

#include <cstddef>
#include <memory>

namespace text {

class UnicodeFont;

// One view of a buffer in one font. It shares ownership of the buffer, so a buffer lives as long
// as any view of it, and for as long as the view lives it has a layout registered with the
// buffer's storage, which is where what the layout knows is kept.
//
// Positions come in two kinds. An offset is a place in the text, in bytes, as the rope counts
// them. A layout position is a place in the text as this view lays it out, in pixels from the
// top left of the first line; scrolling does not change it. The names follow Sublime's plugin
// API (text_to_layout, layout_to_text, layout_extent). Sublime's own TextBufferView calls the
// same three pointToView, viewToPoint, and viewExtents.
//
// The three questions are const because asking changes nothing a caller can see, though the
// storage does lay out, at the first question after an edit, the text that the edit changed.
// Sublime's view keeps its layout handle in a TokenRenderer, which also draws the text; nothing
// here draws, so the view holds the handle.
class TextBufferView final {
public:
    // The font is not owned, and must last until the view is destroyed or given another.
    TextBufferView(std::shared_ptr<TextBuffer> buffer, UnicodeFont* font);
    ~TextBufferView();
    TextBufferView(const TextBufferView&) = delete;
    TextBufferView& operator=(const TextBufferView&) = delete;

    void set_font(UnicodeFont* font);  // Lays the text out again in another font.

    // The size of the text as this view lays it out: the width of its widest line, and the
    // height of all its lines.
    vec2 layout_extents() const;
    // The layout position of the text at `offset`: the pen's x there, and the top of its line.
    // An offset past the end is the end.
    vec2 offset_to_layout(size_t offset) const;
    // The offset of the code point boundary nearest to a layout position, on the line the
    // position is over.
    size_t layout_to_offset(vec2 position) const;

private:
    std::shared_ptr<TextBuffer> buffer_;
    TextStorage::LayoutHandle layout_;
};

}  // namespace text
