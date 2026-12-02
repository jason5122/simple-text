#pragma once

#include "base/color.h"
#include "base/geometry.h"
#include "text/unicode_font.h"

#include <cstddef>
#include <string_view>

namespace text {

// A font for tests, after Sublime's MockUnicodeFont: every code point is one em wide and every
// line two ems high. With an em of 10, a position's x is ten times its column, tabs aside, its y
// is twenty times its line, and a tab stop, being four spaces, falls every 40.
class MockUnicodeFont : public UnicodeFont {
public:
    explicit MockUnicodeFont(float em) : em_{em} {}

    float em_width() override { return em_; }
    bool is_monospace() override { return true; }
    float ascent() override { return em_; }
    float descent() override { return em_ / 2; }
    float height() override { return em_ * 2; }
    float string_width(std::string_view utf8) override {
        size_t code_points = 0;
        for (char c : utf8) code_points += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
        return em_ * static_cast<float>(code_points);
    }
    float measure(char32_t) override { return em_; }
    rect extents(char32_t) override { return {0, -ascent(), em_, ascent() + descent()}; }
    void draw(px_render_context*, vec2, std::string_view, color, bool, color, bool, float, float)
        override {}
    void begin(bool) override {}
    void end() override {}

private:
    float em_;
};

}  // namespace text
