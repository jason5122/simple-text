#pragma once

#include "text/text_buffer.h"
#include "text/text_layout.h"

#include <memory>

namespace text {

class UnicodeFont;

// One view of a buffer in one font. It shares ownership of the buffer, so a buffer lives as long
// as any view of it, and it owns its layout outright.
class TextBufferView final {
public:
    // The font is not owned, and must last until the view is destroyed or given another.
    TextBufferView(std::shared_ptr<TextBuffer> buffer, UnicodeFont* font);
    ~TextBufferView();
    TextBufferView(const TextBufferView&) = delete;
    TextBufferView& operator=(const TextBufferView&) = delete;

    const TextLayout& layout() const { return layout_; }
    void set_font(UnicodeFont* font);  // Replaces the layout with one in the new font.

private:
    std::shared_ptr<TextBuffer> buffer_;
    TextLayout layout_;
};

}  // namespace text
