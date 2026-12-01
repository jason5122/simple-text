#pragma once

#include <string_view>
#include <vector>

namespace editor {

enum class Token { plain, keyword, type, function, string, number, comment };

struct HighlightedRun {
    std::string_view text;
    Token token = Token::plain;
};

using HighlightedLine = std::vector<HighlightedRun>;

// The returned runs borrow their text from the input line.
HighlightedLine highlight_line(std::string_view text);

}  // namespace editor
