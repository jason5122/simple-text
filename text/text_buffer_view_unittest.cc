#include "text/text_buffer_view.h"

#include "base/geometry.h"
#include "text/mock_unicode_font.h"
#include "text/text_buffer.h"

#include <gtest/gtest.h>
#include <memory>
#include <optional>

namespace text {

// With MockUnicodeFont at an em of 10, a code point is 10 wide and a line 20 high.

TEST(TextBufferViewTest, LayoutExtentsAreTheWidestLinesWidthAndTheHeightOfEveryLine) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("ab\ncdef\ng");

    TextBufferView view(buffer, &font);

    vec2 extents = view.layout_extents();
    EXPECT_DOUBLE_EQ(extents.x, 40);
    EXPECT_DOUBLE_EQ(extents.y, 60);
}

TEST(TextBufferViewTest, MapsAnOffsetToWhereItIsDrawn) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("ab\ncdef");
    TextBufferView view(buffer, &font);

    vec2 e = view.offset_to_layout(5);

    EXPECT_DOUBLE_EQ(e.x, 20);
    EXPECT_DOUBLE_EQ(e.y, 20);
}

TEST(TextBufferViewTest, MapsAPositionToTheNearestOffset) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("ab\ncdef");
    TextBufferView view(buffer, &font);

    EXPECT_EQ(view.layout_to_offset({22, 25}), 5u);
}

TEST(TextBufferViewTest, FollowsAnInsertThatAddsALine) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("ab\ncd");
    TextBufferView view(buffer, &font);

    buffer->insert(2, "XYZ\nW");

    ASSERT_EQ(buffer->text().str(), "abXYZ\nW\ncd");
    vec2 extents = view.layout_extents();
    vec2 end_of_w = view.offset_to_layout(7);
    vec2 end_of_cd = view.offset_to_layout(10);
    EXPECT_DOUBLE_EQ(extents.x, 50);
    EXPECT_DOUBLE_EQ(extents.y, 60);
    EXPECT_DOUBLE_EQ(end_of_w.x, 10);
    EXPECT_DOUBLE_EQ(end_of_w.y, 20);
    EXPECT_DOUBLE_EQ(end_of_cd.x, 20);
    EXPECT_DOUBLE_EQ(end_of_cd.y, 40);
}

TEST(TextBufferViewTest, FollowsAnEraseThatJoinsLines) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("abc\nd\nef");
    TextBufferView view(buffer, &font);

    buffer->erase(1, 6);

    ASSERT_EQ(buffer->text().str(), "aef");
    vec2 extents = view.layout_extents();
    EXPECT_DOUBLE_EQ(extents.x, 30);
    EXPECT_DOUBLE_EQ(extents.y, 20);
}

TEST(TextBufferViewTest, ViewsOfOneBufferEachMeasureInTheirOwnFont) {
    MockUnicodeFont small(10);
    MockUnicodeFont large(20);
    auto buffer = std::make_shared<TextBuffer>("ab");
    TextBufferView small_view(buffer, &small);
    TextBufferView large_view(buffer, &large);

    buffer->insert(2, "c");

    EXPECT_DOUBLE_EQ(small_view.layout_extents().x, 30);
    EXPECT_DOUBLE_EQ(large_view.layout_extents().x, 60);
}

TEST(TextBufferViewTest, AViewOutlivesOneCreatedBeforeIt) {
    MockUnicodeFont small(10);
    MockUnicodeFont large(20);
    auto buffer = std::make_shared<TextBuffer>("abc");
    std::optional<TextBufferView> first(std::in_place, buffer, &small);
    TextBufferView second(buffer, &large);

    first.reset();
    buffer->insert(3, "d");

    EXPECT_DOUBLE_EQ(second.layout_extents().x, 80);
}

TEST(TextBufferViewTest, LayoutTracksIntermediateEditsInsideAnAction) {
    MockUnicodeFont font(10);
    auto buffer = std::make_shared<TextBuffer>("a\nbb");
    TextBufferView view(buffer, &font);
    buffer->beginAction();
    buffer->replace(0, 1, "ccc\nd");
    EXPECT_DOUBLE_EQ(view.layout_extents().x, 30);
    TextBufferView second(buffer, &font);
    buffer->erase(3, 6);
    buffer->endAction();
    EXPECT_EQ(buffer->text().str(), "cccbb");
    EXPECT_DOUBLE_EQ(view.layout_extents().x, 50);
    EXPECT_DOUBLE_EQ(second.layout_extents().x, 50);
}

TEST(TextBufferViewTest, SetFontLaysTheTextOutAgainInTheNewFont) {
    MockUnicodeFont small(10);
    MockUnicodeFont large(20);
    auto buffer = std::make_shared<TextBuffer>("ab\ncdef");
    TextBufferView view(buffer, &small);

    view.set_font(&large);

    vec2 extents = view.layout_extents();
    vec2 e = view.offset_to_layout(5);
    EXPECT_DOUBLE_EQ(extents.x, 80);
    EXPECT_DOUBLE_EQ(extents.y, 80);
    EXPECT_DOUBLE_EQ(e.x, 40);
    EXPECT_DOUBLE_EQ(e.y, 40);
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
