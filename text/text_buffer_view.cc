#include "text/text_buffer_view.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace text {

TextBufferView::TextBufferView(std::shared_ptr<TextBuffer> buffer, UnicodeFont* font)
    : buffer_{std::move(buffer)}, layout_{buffer_->text(), font} {
    buffer_->layouts_.push_back(&layout_);
}

TextBufferView::~TextBufferView() { std::erase(buffer_->layouts_, &layout_); }

void TextBufferView::set_font(UnicodeFont* font) { layout_ = TextLayout(buffer_->text(), font); }

}  // namespace text
