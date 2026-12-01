#include "text/text_buffer.h"

#include "base/functional/scope_exit.h"
#include "text/text_layout.h"

#include <algorithm>
#include <utility>

namespace text {

namespace {

historic_position position_at(const Rope& rope, const TextSummary& prefix) {
    const auto line_start = rope.prefix_summary(prefix.bytes - prefix.last_line);
    return {static_cast<long long>(prefix.code_points), static_cast<int>(prefix.lines),
            static_cast<int>(prefix.code_points - line_start.code_points),
            static_cast<int>(prefix.utf16_units - line_start.utf16_units),
            static_cast<int>(prefix.last_line)};
}

}  // namespace

void TextBuffer::insert(size_t offset, std::string_view text) { replace(offset, offset, text); }
void TextBuffer::erase(size_t from, size_t to) { replace(from, to, {}); }
void TextBuffer::clear() { erase(0, rope_.size()); }

void TextBuffer::replace(size_t from, size_t to, std::string_view text) {
    if (from > to) return;
    from = std::min(from, rope_.size());
    to = std::min(to, rope_.size());
    if (from == to && text.empty()) return;

    const auto first = rope_.prefix_summary(from);
    const auto last = from == to ? first : rope_.prefix_summary(to);
    // The caller's text can refer to a chunk about to be erased.
    std::string owned_text(text);
    text = owned_text;
    if (!callbacks_.empty()) {
        addChange(first, last, std::move(owned_text));
        text = pending_changes_.back().str;
    }
    rope_.erase(from, to);
    rope_.insert(from, text);
    const size_t old_lines = last.lines - first.lines + 1;
    const size_t new_lines = 1 + static_cast<size_t>(std::ranges::count(text, '\n'));
    for (auto* layout : layouts_) layout->lines_replaced(rope_, first.lines, old_lines, new_lines);
    notifyTextChanges();
}

void TextBuffer::addChange(const TextSummary& from,
                           const TextSummary& to,
                           std::string replacement) {
    auto a = position_at(rope_, from);
    auto b = from.bytes == to.bytes ? a : position_at(rope_, to);
    pending_changes_.push_back({a, b, static_cast<long long>(to.utf16_units - from.utf16_units),
                                static_cast<long long>(to.bytes - from.bytes),
                                std::move(replacement)});
}

void TextBuffer::endAction() {
    if (action_depth_ == 0) return;
    --action_depth_;
    notifyTextChanges();
}

void TextBuffer::addTextChangedCallback(void* tag, TextChangedCallback&& callback) {
    callbacks_.push_back({tag, std::move(callback)});
}

void TextBuffer::clearCallbacksByTag(void* tag) {
    if (notifying_) {
        for (auto& entry : callbacks_) {
            if (entry.tag == tag) entry.removed = true;
        }
    } else {
        std::erase_if(callbacks_, [tag](const Registration& entry) { return entry.tag == tag; });
    }
}

void TextBuffer::notifyTextChanges() {
    if (notifying_ || action_depth_ != 0 || pending_changes_.empty()) return;
    notifying_ = true;
    base::ScopeExit finish([this] {
        notifying_ = false;
        std::erase_if(callbacks_, [](const Registration& entry) { return entry.removed; });
    });
    // A callback can edit the buffer. Finish delivering this batch to every subscriber
    // before delivering those edits, keeping its borrowed vector stable throughout.
    std::vector<text_change> batch;
    while (action_depth_ == 0 && !pending_changes_.empty()) {
        batch.swap(pending_changes_);
        const size_t count = callbacks_.size();
        for (size_t i = 0; i < count; ++i) {
            auto& entry = callbacks_[i];
            if (!entry.removed) entry.callback(batch);
        }
        batch.clear();
    }
    if (pending_changes_.empty()) pending_changes_.swap(batch);  // Reuse its storage next edit.
}

}  // namespace text
