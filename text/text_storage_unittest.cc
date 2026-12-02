#include "text/text_storage.h"

#include "base/geometry.h"
#include "text/mock_unicode_font.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fuzztest/fuzztest_core.h>
#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace text {

namespace {

// The same answers worked out the slow way, from the whole text, for MockUnicodeFont at an em
// of 10: a code point is 10 wide, a line 20 high, and a tab stop falls every 40.
vec2 naive_offset_to_layout(std::string_view text, size_t offset) {
    double x = 0;
    double y = 0;
    for (char c : text.substr(0, offset)) {
        if (c == '\n') {
            x = 0;
            y += 20;
        } else if (c == '\t') {
            x = (std::floor(x / 40) + 1) * 40;
        } else if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) {
            x += 10;
        }
    }
    return {x, y};
}

double naive_width(std::string_view text) {
    double widest = 0;
    for (size_t offset = 0; offset <= text.size(); offset++) {
        if (offset == text.size() || text[offset] == '\n') {
            widest = std::max(widest, naive_offset_to_layout(text, offset).x);
        }
    }
    return widest;
}

}  // namespace

TEST(TextStorageOffsetToLayoutTest, StartOfTextIsTheOrigin) {
    MockUnicodeFont font(10);
    TextStorage storage("abc");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    vec2 at = storage.offset_to_layout(layout, 0);

    EXPECT_DOUBLE_EQ(at.x, 0);
    EXPECT_DOUBLE_EQ(at.y, 0);
}

TEST(TextStorageOffsetToLayoutTest, XAdvancesByEachCodePointBeforeTheOffset) {
    MockUnicodeFont font(10);
    TextStorage storage("aé漢b");  // One, two, three, and one bytes.
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_DOUBLE_EQ(storage.offset_to_layout(layout, 1).x, 10);
    EXPECT_DOUBLE_EQ(storage.offset_to_layout(layout, 3).x, 20);
    EXPECT_DOUBLE_EQ(storage.offset_to_layout(layout, 6).x, 30);
}

TEST(TextStorageOffsetToLayoutTest, EachLineIsOneLineHeightLowerAndStartsAtZero) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncd\ne");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    vec2 d = storage.offset_to_layout(layout, 4);
    vec2 e = storage.offset_to_layout(layout, 6);

    EXPECT_DOUBLE_EQ(d.x, 10);
    EXPECT_DOUBLE_EQ(d.y, 20);
    EXPECT_DOUBLE_EQ(e.x, 0);
    EXPECT_DOUBLE_EQ(e.y, 40);
}

TEST(TextStorageOffsetToLayoutTest, ATabTakesThePenToTheNextTabStop) {
    MockUnicodeFont font(10);
    TextStorage storage("a\tb\nabcd\te");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_DOUBLE_EQ(storage.offset_to_layout(layout, 2).x, 40);  // After "a" and the tab.
    EXPECT_DOUBLE_EQ(storage.offset_to_layout(layout, 9).x, 80);  // After "abcd" and the tab.
}

TEST(TextStorageOffsetToLayoutTest, FindsAPositionFarAlongALineOfManyChunks) {
    MockUnicodeFont font(10);
    TextStorage storage(std::string(1000, 'x'));
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    vec2 at = storage.offset_to_layout(layout, 777);

    EXPECT_DOUBLE_EQ(at.x, 7770);
    EXPECT_DOUBLE_EQ(at.y, 0);
}

TEST(TextStorageOffsetToLayoutTest, AnOffsetPastTheEndIsWhereTheTextEnds) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncd");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    vec2 at = storage.offset_to_layout(layout, 100);

    EXPECT_DOUBLE_EQ(at.x, 20);
    EXPECT_DOUBLE_EQ(at.y, 20);
}

TEST(TextStorageOffsetToLayoutTest, TheEndOfTextThatEndsWithANewlineIsOnTheLineAfterIt) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\n");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    vec2 at = storage.offset_to_layout(layout, 3);

    EXPECT_DOUBLE_EQ(at.x, 0);
    EXPECT_DOUBLE_EQ(at.y, 20);
}

TEST(TextStorageOffsetToLayoutTest, EmptyTextIsTheOrigin) {
    MockUnicodeFont font(10);
    TextStorage storage("");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    vec2 at = storage.offset_to_layout(layout, 0);

    EXPECT_DOUBLE_EQ(at.x, 0);
    EXPECT_DOUBLE_EQ(at.y, 0);
}

TEST(TextStorageLayoutToOffsetTest, FindsTheBoundaryNearestToX) {
    MockUnicodeFont font(10);
    TextStorage storage("abcd");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_EQ(storage.layout_to_offset(layout, {14, 5}), 1u);
    EXPECT_EQ(storage.layout_to_offset(layout, {16, 5}), 2u);
}

TEST(TextStorageLayoutToOffsetTest, FindsTheLineFromY) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncd\nef");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_EQ(storage.layout_to_offset(layout, {10, 25}), 4u);  // Between "c" and "d".
    EXPECT_EQ(storage.layout_to_offset(layout, {10, 45}), 7u);  // Between "e" and "f".
}

TEST(TextStorageLayoutToOffsetTest, APositionRightOfALineIsTheLinesEnd) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncd");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_EQ(storage.layout_to_offset(layout, {1000, 5}), 2u);
}

TEST(TextStorageLayoutToOffsetTest, APositionBelowTheTextIsOnTheLastLine) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncd");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_EQ(storage.layout_to_offset(layout, {10, 1000}), 4u);
}

TEST(TextStorageLayoutToOffsetTest, APositionAboveTheTextIsOnTheFirstLine) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncd");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_EQ(storage.layout_to_offset(layout, {10, -50}), 1u);
}

TEST(TextStorageLayoutToOffsetTest, FindsAPositionFarAlongALineOfManyChunks) {
    MockUnicodeFont font(10);
    TextStorage storage(std::string(1000, 'x'));
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_EQ(storage.layout_to_offset(layout, {7774, 5}), 777u);
}

TEST(TextStorageLayoutToOffsetTest, ATabIsOneStepFromWhereItStartsToItsTabStop) {
    MockUnicodeFont font(10);
    TextStorage storage("a\tb");  // The tab runs from 10 to 40, so its middle is 25.
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_EQ(storage.layout_to_offset(layout, {24, 5}), 1u);
    EXPECT_EQ(storage.layout_to_offset(layout, {26, 5}), 2u);
}

TEST(TextStorageLayoutToOffsetTest, AnEmptyLastLineIsTheEndOfTheText) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\n");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_EQ(storage.layout_to_offset(layout, {30, 25}), 3u);
}

TEST(TextStorageLayoutToOffsetTest, EmptyTextHasOnlyOffsetZero) {
    MockUnicodeFont font(10);
    TextStorage storage("");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_EQ(storage.layout_to_offset(layout, {30, 25}), 0u);
}

TEST(TextStorageWidthTest, IsTheWidestLines) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncdef\ng");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_DOUBLE_EQ(storage.width(layout), 40);
}

TEST(TextStorageWidthTest, CountsALineOfManyChunksWhole) {
    MockUnicodeFont font(10);
    TextStorage storage(std::string(1000, 'x') + "\nab");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_DOUBLE_EQ(storage.width(layout), 10000);
}

TEST(TextStorageWidthTest, EmptyTextHasNoWidth) {
    MockUnicodeFont font(10);
    TextStorage storage("");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_DOUBLE_EQ(storage.width(layout), 0);
}

TEST(TextStorageHeightTest, IsTheFontsHeightForEveryLine) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncdef\ng");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_DOUBLE_EQ(storage.height(layout), 60);
}

TEST(TextStorageHeightTest, EmptyTextIsOneLineHigh) {
    MockUnicodeFont font(10);
    TextStorage storage("");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_DOUBLE_EQ(storage.height(layout), 20);
}

TEST(TextStorageEditTest, AnInsertMovesTheRestOfItsLineRightThroughEveryLaterChunk) {
    MockUnicodeFont font(10);
    TextStorage storage(std::string(1000, 'x'));
    TextStorage::LayoutHandle layout = storage.add_layout(&font);
    ASSERT_DOUBLE_EQ(storage.offset_to_layout(layout, 900).x, 9000);

    storage.insert(0, "ab");

    EXPECT_DOUBLE_EQ(storage.offset_to_layout(layout, 902).x, 9020);
}

TEST(TextStorageEditTest, AnInsertLeavesLaterLinesWhereTheyWere) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncd");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);
    ASSERT_DOUBLE_EQ(storage.offset_to_layout(layout, 4).x, 10);

    storage.insert(0, "x");

    vec2 d = storage.offset_to_layout(layout, 5);
    EXPECT_DOUBLE_EQ(d.x, 10);
    EXPECT_DOUBLE_EQ(d.y, 20);
}

TEST(TextStorageEditTest, AnEraseOfWholeChunksMovesTheRestOfTheLineLeft) {
    MockUnicodeFont font(10);
    TextStorage storage(std::string(1000, 'x'));
    TextStorage::LayoutHandle layout = storage.add_layout(&font);
    ASSERT_DOUBLE_EQ(storage.offset_to_layout(layout, 900).x, 9000);

    storage.erase(100, 400);

    EXPECT_DOUBLE_EQ(storage.offset_to_layout(layout, 600).x, 6000);
    EXPECT_DOUBLE_EQ(storage.width(layout), 7000);
}

TEST(TextStorageEditTest, AnInsertedNewlineMovesTheRestToTheStartOfTheNextLine) {
    MockUnicodeFont font(10);
    TextStorage storage("abcd");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);
    ASSERT_DOUBLE_EQ(storage.offset_to_layout(layout, 2).x, 20);

    storage.insert(2, "\n");

    vec2 c = storage.offset_to_layout(layout, 3);
    EXPECT_DOUBLE_EQ(c.x, 0);
    EXPECT_DOUBLE_EQ(c.y, 20);
}

TEST(TextStorageEditTest, WidthFollowsAnEraseOfTheWidestLine) {
    MockUnicodeFont font(10);
    TextStorage storage("ab\ncdef");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);
    ASSERT_DOUBLE_EQ(storage.width(layout), 40);

    storage.erase(3, 7);

    EXPECT_DOUBLE_EQ(storage.width(layout), 20);
}

TEST(TextStorageLayoutsTest, EachLayoutMeasuresInItsOwnFont) {
    MockUnicodeFont small(10);
    MockUnicodeFont large(25);
    TextStorage storage("abcd");
    TextStorage::LayoutHandle small_layout = storage.add_layout(&small);
    TextStorage::LayoutHandle large_layout = storage.add_layout(&large);

    EXPECT_DOUBLE_EQ(storage.offset_to_layout(small_layout, 3).x, 30);
    EXPECT_DOUBLE_EQ(storage.offset_to_layout(large_layout, 3).x, 75);
}

TEST(TextStorageLayoutsTest, ALayoutAddedAfterAnEditSeesTheEditedText) {
    MockUnicodeFont font(10);
    TextStorage storage("ab");
    storage.insert(0, "xyz\n");

    TextStorage::LayoutHandle layout = storage.add_layout(&font);

    EXPECT_DOUBLE_EQ(storage.width(layout), 30);
}

TEST(TextStorageLayoutsTest, RemovingALayoutLeavesALaterOneAnsweringInItsOwnFont) {
    MockUnicodeFont small(10);
    MockUnicodeFont large(25);
    TextStorage storage(std::string(1000, 'x'));
    TextStorage::LayoutHandle small_layout = storage.add_layout(&small);
    TextStorage::LayoutHandle large_layout = storage.add_layout(&large);
    ASSERT_DOUBLE_EQ(storage.offset_to_layout(large_layout, 900).x, 22500);

    storage.remove_layout(small_layout);
    storage.insert(0, "ab");

    EXPECT_DOUBLE_EQ(storage.offset_to_layout(large_layout, 902).x, 22550);
    EXPECT_TRUE(storage.text().check_invariants());
}

TEST(TextStorageLayoutsTest, ViewsSurviveRootSplitsMergesAndRefillingAnEmptyRope) {
    MockUnicodeFont small(10);
    MockUnicodeFont medium(15);
    MockUnicodeFont large(25);
    TextStorage storage("");
    auto first = storage.add_layout(&small);
    auto middle = storage.add_layout(&medium);
    auto last = storage.add_layout(&large);

    const std::string line(128 * 1024, 'a');
    storage.insert(0, line);
    EXPECT_DOUBLE_EQ(storage.width(last), 25 * line.size());
    EXPECT_DOUBLE_EQ(storage.width(first), 10 * line.size());

    storage.insert(128, "\n" + line + "\n");
    storage.remove_layout(middle);
    EXPECT_DOUBLE_EQ(storage.width(last), 25 * line.size());
    EXPECT_EQ(storage.layout_to_offset(last, {250, 50}), 139u);
    EXPECT_DOUBLE_EQ(storage.offset_to_layout(first, 139).x, 100);

    storage.erase(1, storage.text().size() - 2);
    EXPECT_DOUBLE_EQ(storage.width(first), 30);
    EXPECT_DOUBLE_EQ(storage.width(last), 75);
    storage.erase(0, 3);
    EXPECT_DOUBLE_EQ(storage.width(last), 0);
    storage.insert(0, "ab");
    EXPECT_DOUBLE_EQ(storage.width(last), 50);
    EXPECT_DOUBLE_EQ(storage.width(first), 20);
    EXPECT_TRUE(storage.text().check_invariants());
}

TEST(TextStorageEditTest, OnlyRemeasuresTheEditedChunkWhenTheNextEntryPositionIsUnchanged) {
    class CountingFont : public MockUnicodeFont {
    public:
        CountingFont() : MockUnicodeFont(10) {}
        float string_width(std::string_view text) override {
            measured_bytes += text.size();
            return MockUnicodeFont::string_width(text);
        }
        size_t measured_bytes = 0;
    } font;
    std::string text;
    const std::string line = std::string(127, 'a') + "\n";
    for (int i = 0; i < 1000; ++i) text += line;
    TextStorage storage(text);
    auto view = storage.add_layout(&font);
    ASSERT_DOUBLE_EQ(storage.width(view), 1270);
    font.measured_bytes = 0;

    storage.erase(128 * 500, 128 * 500 + 1);
    EXPECT_EQ(font.measured_bytes, 0u);
    EXPECT_DOUBLE_EQ(storage.width(view), 1270);
    EXPECT_EQ(font.measured_bytes, 126u);
    EXPECT_DOUBLE_EQ(storage.width(view), 1270);
    EXPECT_EQ(font.measured_bytes, 126u);
}

// Applies the edits to a storage and to a string, and after each one checks the storage's
// answers against ones worked out from the string. Offsets are sampled so that long texts stay
// quick. An edit is an insert or an erase, an offset, a length to erase, and text to insert.
void LayoutMatchesBruteForceAfterEdits(
    const std::vector<std::tuple<bool, int, int, std::string>>& edits) {
    MockUnicodeFont font(10);
    TextStorage storage("");
    TextStorage::LayoutHandle layout = storage.add_layout(&font);
    std::string expected;
    for (const auto& [is_insert, at, length, text] : edits) {
        size_t offset = std::min(static_cast<size_t>(at), expected.size());
        if (is_insert) {
            storage.insert(offset, text);
            expected.insert(offset, text);
        } else {
            size_t end = std::min(offset + static_cast<size_t>(length), expected.size());
            storage.erase(offset, end);
            expected.erase(offset, end - offset);
        }

        ASSERT_EQ(storage.text().str(), expected);
        EXPECT_DOUBLE_EQ(storage.width(layout), naive_width(expected));
        ASSERT_TRUE(storage.text().check_invariants());
        size_t stride = std::max<size_t>(1, expected.size() / 64);
        for (size_t probe = 0; probe <= expected.size(); probe += stride) {
            vec2 want = naive_offset_to_layout(expected, probe);
            vec2 got = storage.offset_to_layout(layout, probe);
            EXPECT_DOUBLE_EQ(got.x, want.x) << "offset " << probe;
            EXPECT_DOUBLE_EQ(got.y, want.y) << "offset " << probe;
            // A boundary's own position is nearer to it than to any other.
            EXPECT_EQ(storage.layout_to_offset(layout, {want.x, want.y + 10}), probe);
        }
    }
}
FUZZ_TEST(TextStorageFuzzTest, LayoutMatchesBruteForceAfterEdits)
    .WithDomains(fuzztest::VectorOf(fuzztest::TupleOf(
        fuzztest::Arbitrary<bool>(),
        fuzztest::InRange(0, 2000),
        fuzztest::InRange(0, 300),
        fuzztest::StringOf(fuzztest::ElementOf({'a', 'b', ' ', '\t', '\n'})).WithMaxSize(400))));

}  // namespace text
