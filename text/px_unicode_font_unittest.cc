#include "text/px_unicode_font.h"

#include "base/color.h"
#include "base/geometry.h"
#include "fx/fx.h"
#include "px/px.h"

#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <vector>

namespace text {

namespace {

// One run of glyphs as the font handed it to the render context.
struct Draw {
    vec2 position;
    color value;
    float advance = 0;
    bool clipped = false;
    float clip_start = 0;
    float clip_end = 0;
};

// Records what it is asked to draw, and draws nothing.
class RecordingContext final : public px_render_context {
public:
    void draw_rect(rect, fill_mode) override {}
    void draw_shaped_text(
        px_font_t*, vec2 position, color value, fx_layout* layout, bool) override {
        draws.push_back({position, value, layout->advance});
    }
    void draw_shaped_text_clipped(px_font_t*,
                                  vec2 position,
                                  color value,
                                  fx_layout* layout,
                                  bool,
                                  float clip_start,
                                  float clip_end) override {
        draws.push_back({position, value, layout->advance, true, clip_start, clip_end});
    }
    void translate(double, double) override {}
    void scale(double, double) override {}
    void restrict_clip_rect(rect) override {}
    void push_state(bool) override {}
    void pop_state() override {}
    vec2 get_translation() override { return {}; }
    vec2 get_scale() override { return {1.0, 1.0}; }
    recti get_clip_rect() override { return {}; }
    double dpi_scale_factor() override { return 1.0; }

    std::vector<Draw> draws;
};

constexpr color kText = color::from_normalised(0, 0, 0, 1);
constexpr color kSpace = color::from_normalised(1, 0, 0, 1);

}  // namespace

class PxUnicodeFontTest : public testing::Test {
protected:
    void SetUp() override { ASSERT_NE(platform_font_, nullptr); }

    px_font_t* platform_font_ = px_create_font("system", 12.0f);
};

TEST_F(PxUnicodeFontTest, ReportsThePlatformFontsMetrics) {
    px_unicode_font font(platform_font_);
    px_font_metrics metrics = px_font_get_metrics(platform_font_);

    EXPECT_GT(font.em_width(), 0.0f);
    EXPECT_FLOAT_EQ(font.em_width(), px_font_em_width(platform_font_));
    EXPECT_EQ(font.is_monospace(), px_font_is_monospace(platform_font_));
    EXPECT_GT(font.ascent(), 0.0f);
    EXPECT_FLOAT_EQ(font.ascent(), metrics.ascent);
    EXPECT_GT(font.descent(), 0.0f);
    EXPECT_FLOAT_EQ(font.descent(), metrics.descent);
    EXPECT_GT(font.height(), 0.0f);
    EXPECT_FLOAT_EQ(font.height(), metrics.line_height);
}

TEST_F(PxUnicodeFontTest, StringWidthIsTheSumOfItsCodePointsMeasures) {
    px_unicode_font font(platform_font_);

    EXPECT_GT(font.measure(U'a'), 0.0f);
    EXPECT_FLOAT_EQ(font.string_width("ab"), font.measure(U'a') + font.measure(U'b'));
}

TEST_F(PxUnicodeFontTest, ExtentsOfALetterReachAboveTheBaseline) {
    px_unicode_font font(platform_font_);

    rect bounds = font.extents(U'a');

    EXPECT_GT(bounds.w, 0.0);
    EXPECT_GT(bounds.h, 0.0);
    EXPECT_LT(bounds.y, 0.0);
    EXPECT_LE(std::abs(bounds.y), std::ceil(font.ascent()));
}

TEST_F(PxUnicodeFontTest, DrawsTheTextFromItsPositionInItsColor) {
    px_unicode_font font(platform_font_);
    RecordingContext context;

    font.draw(&context, {10, 20}, "ab", kText, false, kSpace, false, 0, 0);

    ASSERT_FALSE(context.draws.empty());
    EXPECT_DOUBLE_EQ(context.draws.front().position.x, 10);
    EXPECT_DOUBLE_EQ(context.draws.front().position.y, 20);
    float advance = 0;
    for (const Draw& draw : context.draws) {
        EXPECT_EQ(draw.value, kText);
        EXPECT_FALSE(draw.clipped);
        advance += draw.advance;
    }
    EXPECT_FLOAT_EQ(advance, font.string_width("ab"));
}

TEST_F(PxUnicodeFontTest, DrawsSpacesAsMarksInTheirOwnColorWhenAsked) {
    px_unicode_font font(platform_font_);
    RecordingContext plain;
    RecordingContext marked;

    font.draw(&plain, {0, 0}, "a b", kText, false, kSpace, false, 0, 0);
    font.draw(&marked, {0, 0}, "a b", kText, true, kSpace, false, 0, 0);

    auto in_space_color = [](const Draw& draw) { return draw.value == kSpace; };
    EXPECT_EQ(std::ranges::count_if(plain.draws, in_space_color), 0);
    EXPECT_EQ(std::ranges::count_if(marked.draws, in_space_color), 1);
}

TEST_F(PxUnicodeFontTest, ClipsBetweenTheGivenPositionsWhenAsked) {
    px_unicode_font font(platform_font_);
    RecordingContext context;

    font.draw(&context, {0, 0}, "ab", kText, false, kSpace, true, 5, 15);

    ASSERT_FALSE(context.draws.empty());
    for (const Draw& draw : context.draws) {
        EXPECT_TRUE(draw.clipped);
        EXPECT_FLOAT_EQ(draw.clip_start, 5);
        EXPECT_FLOAT_EQ(draw.clip_end, 15);
    }
}

}  // namespace text
