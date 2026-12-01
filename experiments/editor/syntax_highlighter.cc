#include "experiments/editor/syntax_highlighter.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace editor {
namespace {

constexpr std::array<std::string_view, 11> kKeywords = {
    "class",   "const",   "constexpr", "explicit", "for",  "namespace",
    "nullptr", "private", "public",    "struct",   "void",
};

constexpr std::array<std::string_view, 14> kTypes = {
    "AtlasEntry", "FontAtlas",   "GlyphBatch", "GlyphPosition", "LineRenderer",
    "ShapeCache", "ShapedLine",  "double",     "float",         "size_t",
    "std",        "string_view", "uint32_t",   "vec2",
};

template <size_t Size>
bool contains_token(const std::array<std::string_view, Size>& tokens, std::string_view token) {
    return std::find(tokens.begin(), tokens.end(), token) != tokens.end();
}

bool is_identifier_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool is_identifier_continue(char c) { return is_identifier_start(c) || (c >= '0' && c <= '9'); }

}  // namespace

HighlightedLine highlight_line(std::string_view text) {
    HighlightedLine result;
    for (size_t start = 0; start < text.size();) {
        size_t end = start + 1;
        Token token = Token::plain;
        const char c = text[start];

        if (c == '/' && end < text.size() && text[end] == '/') {
            end = text.size();
            token = Token::comment;
        } else if (c == ' ' || c == '\t') {
            while (end < text.size() && (text[end] == ' ' || text[end] == '\t')) {
                ++end;
            }
        } else if (c == '"') {
            while (end < text.size()) {
                if (text[end] == '\\' && end + 1 < text.size()) {
                    end += 2;
                } else if (text[end++] == '"') {
                    break;
                }
            }
            token = Token::string;
        } else if (c >= '0' && c <= '9') {
            while (end < text.size() && ((text[end] >= '0' && text[end] <= '9') ||
                                         text[end] == '.' || text[end] == 'f')) {
                ++end;
            }
            token = Token::number;
        } else if (is_identifier_start(c)) {
            while (end < text.size() && is_identifier_continue(text[end])) {
                ++end;
            }
            const std::string_view word = text.substr(start, end - start);
            size_t next = end;
            while (next < text.size() && text[next] == ' ') {
                ++next;
            }
            if (contains_token(kKeywords, word)) {
                token = Token::keyword;
            } else if (contains_token(kTypes, word)) {
                token = Token::type;
            } else if (next < text.size() && text[next] == '(') {
                token = Token::function;
            }
        }

        result.push_back({.text = text.substr(start, end - start), .token = token});
        start = end;
    }
    return result;
}

}  // namespace editor
