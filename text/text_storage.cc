#include "text/text_storage.h"

#include "base/unicode.h"
#include "text/unicode_font.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>

namespace text {

namespace {

// The pen as it moves through text: where it is, and the furthest right it has been at the end
// of a line or of the text.
struct Pen {
    double x = 0;
    double furthest = 0;
};

double next_tab_stop(double x, double tab_width) {
    return (std::floor(x / tab_width) + 1) * tab_width;
}

// Moves the pen from x through the text. A tab takes it to the next tab stop and a newline back
// to 0; each stretch between those is measured whole by the font. Sublime runs its word wrapper
// over a bucket's tokens here.
Pen walk(UnicodeFont* font, double tab_width, double x, std::string_view text) {
    Pen pen{.x = x};
    while (true) {
        size_t stop = text.find_first_of("\t\n");
        pen.x += font->string_width(text.substr(0, stop));
        if (stop == std::string_view::npos) break;
        if (text[stop] == '\t') {
            pen.x = next_tab_stop(pen.x, tab_width);
        } else {
            pen.furthest = std::max(pen.furthest, pen.x);
            pen.x = 0;
        }
        text.remove_prefix(stop + 1);
    }
    pen.furthest = std::max(pen.furthest, pen.x);
    return pen;
}

void remove_layout_from_node(const Rope::Chunks::Node& node, size_t index) {
    if (index < node.cache.size()) node.cache.erase(node.cache.begin() + index);
    if (!node.leaf) {
        for (int i = 0; i < node.count; ++i) remove_layout_from_node(*node.children[i], index);
    }
}

}  // namespace

TextStorage::LayoutHandle TextStorage::add_layout(UnicodeFont* font) {
    return layouts_.insert(layouts_.end(), {.index = layouts_.size(),
                                            .font = font,
                                            .tab_width = 4.0 * font->measure(U' '),
                                            .line_height = font->height()});
}

void TextStorage::remove_layout(LayoutHandle layout) {
    remove_layout_from_node(*rope_.chunks().root(), layout->index);
    for (auto later = layouts_.erase(layout); later != layouts_.end(); ++later) --later->index;
}

// Visit in text order so each entry starts where its predecessor ended. A
// cached subtree with the same entry_x can be skipped in its entirety.
ChunkLayout TextStorage::measure_node(const Rope::Chunks::Node& node,
                                      const Layout& layout,
                                      double entry_x) {
    if (node.cache.size() <= layout.index) node.cache.resize(layout.index + 1);
    auto& entries = node.cache[layout.index];
    double x = entry_x;
    double width = 0;
    for (int i = 0; i < node.count; ++i) {
        ChunkLayout& entry = entries[i];
        if (entry.entry_x != x) {
            if (node.leaf) {
                Pen pen = walk(layout.font, layout.tab_width, x, node.items[i].text());
                entry = {.entry_x = x, .exit_x = pen.x, .width = pen.furthest};
            } else {
                entry = measure_node(*node.children[i], layout, x);
            }
        }
        x = entry.exit_x;
        width = std::max(width, entry.width);
    }
    return {.entry_x = entry_x, .exit_x = x, .width = width};
}

double TextStorage::width(LayoutHandle layout) {
    return measure_node(*rope_.chunks().root(), *layout, 0).width;
}

double TextStorage::height(LayoutHandle layout) const {
    return static_cast<double>(rope_.line_count()) * layout->line_height;
}

vec2 TextStorage::offset_to_layout(LayoutHandle layout, size_t offset) {
    ChunkLayout total = measure_node(*rope_.chunks().root(), *layout, 0);
    if (offset >= rope_.size()) {
        return {total.exit_x, static_cast<double>(rope_.summary().lines) * layout->line_height};
    }
    auto it = rope_.chunk_at(offset);
    std::string_view head = it->text().substr(0, offset - it.start().bytes);
    size_t line = it.start().lines + static_cast<size_t>(std::ranges::count(head, '\n'));
    // A newline in that text is a second place where the pen is known, and a nearer one.
    double x = it.cached(layout->index).entry_x;
    if (size_t newline = head.rfind('\n'); newline != std::string_view::npos) {
        head.remove_prefix(newline + 1);
        x = 0;
    }
    Pen pen = walk(layout->font, layout->tab_width, x, head);
    return {pen.x, static_cast<double>(line) * layout->line_height};
}

size_t TextStorage::layout_to_offset(LayoutHandle layout, vec2 position) {
    const auto& chunks = rope_.chunks();
    if (chunks.empty()) return 0;
    measure_node(*chunks.root(), *layout, 0);
    double row = std::clamp(std::floor(position.y / layout->line_height), 0.0,
                            static_cast<double>(rope_.summary().lines));
    auto [it, pos] = rope_.line_at(static_cast<size_t>(row));
    double target = std::max(position.x, 0.0);

    // Then along the line, a chunk at a time. The pen is at 0 where the line begins.
    double x = 0;
    while (true) {
        std::string_view stretch = it->text().substr(pos);
        size_t newline = stretch.find('\n');
        stretch = stretch.substr(0, newline);
        size_t stretch_start = it.start().bytes + pos;
        Rope::Chunks::iterator next = it;
        ++next;
        // A chunk that the line runs through and out of, and that the pen leaves without having
        // reached the target, cannot hold the answer. Its layout says where the pen leaves it,
        // so it is passed over unmeasured.
        double exit_x = it.cached(layout->index).exit_x;
        if (newline == std::string_view::npos && next != chunks.end() && exit_x <= target) {
            x = exit_x;
            it = next;
            pos = 0;
            continue;
        }
        // The answer is in this chunk or at its end. Walk it a code point at a time from where
        // the pen entered, stopping at the first code point whose middle is past the target.
        for (size_t i = 0; i < stretch.size();) {
            size_t length = base::utf8_sequence_length(stretch[i]);
            double after = stretch[i] == '\t'
                               ? next_tab_stop(x, layout->tab_width)
                               : x + layout->font->string_width(stretch.substr(i, length));
            if (target < (x + after) / 2) return stretch_start + i;
            x = after;
            i += length;
        }
        return stretch_start + stretch.size();
    }
}

}  // namespace text
