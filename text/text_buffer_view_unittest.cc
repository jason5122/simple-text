#include "text/text_buffer_view.h"

#include "text/rope.h"
#include "text/text_buffer.h"
#include "text/text_layout.h"
#include "text/unicode_font.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <memory>
#include <string_view>

namespace text {

namespace {

// After Sublime's MockUnicodeFont: every code point is one em wide, so a stretch of text is as
// wide as its length in code points times the em.
class MockUnicodeFont : public UnicodeFont {
public:
    explicit MockUnicodeFont(float em) : em_{em} {}

    float em_width() override { return em_; }
    bool is_monospace() override { return true; }
    float ascent() override { return em_; }
    float descent() override { return em_ / 2; }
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

}  // namespace

TEST(TextLayoutTest, MeasuresEveryLineAndFindsTheWidest) {
    MockUnicodeFont font(10);
    Rope text("ab\ncdef\ng");

    TextLayout layout(text, &font);

    EXPECT_FLOAT_EQ(layout.line_width(0), 20);
    EXPECT_FLOAT_EQ(layout.line_width(1), 40);
    EXPECT_FLOAT_EQ(layout.line_width(2), 10);
    EXPECT_FLOAT_EQ(layout.width(), 40);
    EXPECT_EQ(layout.widest_line(), 1u);
}

TEST(TextLayoutTest, EmptyTextIsOneLineOfNoWidth) {
    MockUnicodeFont font(10);
    Rope text;

    TextLayout layout(text, &font);

    EXPECT_FLOAT_EQ(layout.line_width(0), 0);
    EXPECT_FLOAT_EQ(layout.width(), 0);
    EXPECT_EQ(layout.widest_line(), 0u);
}

// With an em of 10, tab stops fall every 40.
TEST(TextLayoutTest, TabEndsAtTheNextTabStop) {
    MockUnicodeFont font(10);
    Rope text("\tb\na\tb\nabcd\tb");

    TextLayout layout(text, &font);

    EXPECT_FLOAT_EQ(layout.line_width(0), 50);  // The tab ends at 40.
    EXPECT_FLOAT_EQ(layout.line_width(1), 50);  // So does this one, from 10.
    EXPECT_FLOAT_EQ(layout.line_width(2), 90);  // From 40, the next stop is 80.
}

TEST(TextBufferViewTest, FollowsAnInsertThatAddsALine) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("ab\ncd");
    TextBufferView view(buffer, &font);

    buffer->insert(2, "XYZ\nW");

    ASSERT_EQ(buffer->text().str(), "abXYZ\nW\ncd");
    EXPECT_FLOAT_EQ(view.layout().line_width(0), 50);
    EXPECT_FLOAT_EQ(view.layout().line_width(1), 10);
    EXPECT_FLOAT_EQ(view.layout().line_width(2), 20);
    EXPECT_FLOAT_EQ(view.layout().width(), 50);
}

TEST(TextBufferViewTest, FollowsAnEraseThatJoinsLines) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("abc\nd\nef");
    TextBufferView view(buffer, &font);

    buffer->erase(1, 6);

    ASSERT_EQ(buffer->text().str(), "aef");
    EXPECT_FLOAT_EQ(view.layout().line_width(0), 30);
    EXPECT_FLOAT_EQ(view.layout().width(), 30);
}

TEST(TextBufferViewTest, ViewsOfOneBufferEachMeasureInTheirOwnFont) {
    MockUnicodeFont small(10);
    MockUnicodeFont large(20);
    auto buffer = std::make_shared<TextBuffer>("ab");
    TextBufferView small_view(buffer, &small);
    TextBufferView large_view(buffer, &large);

    buffer->insert(2, "c");

    EXPECT_FLOAT_EQ(small_view.layout().width(), 30);
    EXPECT_FLOAT_EQ(large_view.layout().width(), 60);
}

TEST(TextBufferViewTest, LayoutTracksIntermediateEditsInsideAnAction) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("a\nbb");
    TextBufferView view(buffer, &font);
    buffer->beginAction();
    buffer->replace(0, 1, "ccc\nd");
    EXPECT_FLOAT_EQ(view.layout().width(), 30);
    TextBufferView second(buffer, &font);
    buffer->erase(3, 6);
    buffer->endAction();
    EXPECT_EQ(buffer->text().str(), "cccbb");
    EXPECT_FLOAT_EQ(view.layout().width(), 50);
    EXPECT_FLOAT_EQ(second.layout().width(), 50);
}

TEST(TextBufferViewTest, SetFontMeasuresAgainInTheNewFont) {
    MockUnicodeFont small(10);
    MockUnicodeFont large(20);
    auto buffer = std::make_shared<TextBuffer>("ab\ncdef");
    TextBufferView view(buffer, &small);

    view.set_font(&large);

    EXPECT_FLOAT_EQ(view.layout().line_width(0), 40);
    EXPECT_FLOAT_EQ(view.layout().width(), 80);
}

TEST(TextBufferViewTest, KeepsItsBufferAlive) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("ab");
    std::weak_ptr<TextBuffer> weak = buffer;
    {
        TextBufferView view(buffer, &font);
        buffer.reset();
        EXPECT_FALSE(weak.expired());
    }
    EXPECT_TRUE(weak.expired());
}

}  // namespace text
