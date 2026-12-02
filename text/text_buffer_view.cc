#include "text/text_buffer_view.h"

#include <cstddef>
#include <memory>
#include <utility>

namespace text {

TextBufferView::TextBufferView(std::shared_ptr<TextBuffer> buffer, UnicodeFont* font)
    : buffer_{std::move(buffer)}, layout_{buffer_->storage_.add_layout(font)} {}

TextBufferView::~TextBufferView() { buffer_->storage_.remove_layout(layout_); }

void TextBufferView::set_font(UnicodeFont* font) {
    buffer_->storage_.remove_layout(layout_);
    layout_ = buffer_->storage_.add_layout(font);
}

vec2 TextBufferView::layout_extents() const {
    TextStorage& storage = buffer_->storage_;
    return {storage.width(layout_), storage.height(layout_)};
}

vec2 TextBufferView::offset_to_layout(size_t offset) const {
    return buffer_->storage_.offset_to_layout(layout_, offset);
}

size_t TextBufferView::layout_to_offset(vec2 position) const {
    return buffer_->storage_.layout_to_offset(layout_, position);
}

}  // namespace text
