#pragma once

#include "base/function.h"
#include "text/rope.h"
#include "text/text_storage.h"

#include <cstddef>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace text {

// Coordinates in the document immediately before this edit. pt and col count code points.
struct historic_position {
    long long pt;
    int row;
    int col;
    int col_utf16;
    int col_utf8;

    bool operator==(const historic_position&) const = default;
};

struct text_change {
    historic_position a;
    historic_position b;
    long long len_utf16;  // Removed text, including any newlines.
    long long len_utf8;
    std::string str;  // UTF-8 replacement for [a, b).

    bool operator==(const text_change&) const = default;
};

class TextBuffer {
public:
    using TextChangedCallback = base::function<void(const std::vector<text_change>&)>;

    explicit TextBuffer(std::string_view text) : storage_{text} {}

    const Rope& text() const { return storage_.text(); }

    // Edit offsets are UTF-8 byte offsets into the rope.
    void insert(size_t offset, std::string_view text);
    void erase(size_t from, size_t to);
    void replace(size_t from, size_t to, std::string_view text);
    void clear();

    // Standalone edits notify immediately. Nested actions deliver one ordered batch at
    // the outer endAction. Each record's coordinates include the preceding edits.
    void beginAction() { ++action_depth_; }
    void endAction();

    // Callbacks borrow the batch for the call. Clearing a tag skips its remaining callbacks.
    void addTextChangedCallback(void* tag, TextChangedCallback&& callback);
    void clearCallbacksByTag(void* tag);

private:
    friend class TextBufferView;
    struct Registration {
        void* tag;
        TextChangedCallback callback;
        bool removed = false;
    };

    void addChange(const TextSummary& from, const TextSummary& to, std::string replacement);
    void notifyTextChanges();

    // The text, and what each view's layout knows about it: a view registers its layout here.
    // A layout asked in the middle of an action answers for the text as it stands then.
    TextStorage storage_;
    std::vector<text_change> pending_changes_;
    size_t action_depth_ = 0;
    // Appending to a deque keeps the executing callable at a stable address.
    std::deque<Registration> callbacks_;
    bool notifying_ = false;
};

}  // namespace text
