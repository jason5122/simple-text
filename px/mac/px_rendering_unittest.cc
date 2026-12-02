#include "fx/fx.h"
#include "px/mac/px_offscreen_mac.h"
#include "px/skia_render_context.h"
#include <gtest/gtest.h>
#include <memory>
#include <vector>

namespace {

constexpr int width = 192;
constexpr int line = 36;
constexpr int height = line * 3;
constexpr uint32_t white = 0xffffffff;
constexpr rect bounds{0, 0, width, height};

class GlyphRanges : public dummy_px_window_event_handler {
public:
    px_offscreen_t* nested_target = nullptr;

    void paint(px_render_context* rc, rect, const rect*, int) override {
        auto* font = px_create_font("Menlo", 22);
        ASSERT_NE(font, nullptr);
        auto layout = px_shape_text(font, "MMMMMMMMMMMM");
        ASSERT_TRUE(layout);
        const color ink = fcolor{0, 0, 0, 1};
        rc->draw_rect(bounds, fcolor{1, 1, 1, 1});
        rc->translate(3, 0);
        rc->begin_text_batch();
        rc->draw_shaped_text(font, {0, 24}, ink, layout.get(), true);
        rc->draw_shaped_text_clipped(font, {0, 24 + line}, ink, layout.get(), true, 28, 60);
        rc->draw_shaped_text_faded(font, {0, 24 + 2 * line}, ink, layout.get(), true, 28, 60);
        if (nested_target) {
            GlyphRanges inner;
            ASSERT_TRUE(px_offscreen_paint(nested_target, &inner));
        }
        rc->end_text_batch();
    }
};

void check_ranges(const uint32_t* pixels) {
    ASSERT_NE(pixels, nullptr);
    int clipped_ink = 0;
    int faded_ink = 0;
    for (int y = 0; y < line; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto* p = pixels + width * y + x;
            const auto clipped = p[width * line];
            const auto faded = p[width * 2 * line];
            ASSERT_EQ(clipped, x >= 31 && x < 63 ? *p : white) << x << ", " << y;
            if (x < 31) ASSERT_EQ(faded, *p);
            if (x >= 63) ASSERT_EQ(faded, white);
            if (clipped != white) ++clipped_ink;
            if (clipped != white && faded != *p && faded != white) ++faded_ink;
        }
    }
    EXPECT_GT(clipped_ink, 0);
    EXPECT_GT(faded_ink, 0);
}

TEST(GlyphRangeTest, Software) {
    std::vector<uint32_t> pixels(width * height);
    skia_render_context rc({pixels.data(), width, height, width}, {0, 0, width, height}, 1);
    GlyphRanges scene;
    scene.paint(&rc, bounds, &bounds, 1);
    check_ranges(pixels.data());
}

TEST(GlyphRangeTest, OffscreenGPU) {
    using surface = std::unique_ptr<px_offscreen_t, decltype(&px_destroy_offscreen)>;
    GlyphRanges scene;
    for (int i = 0; i < 2; ++i) {
        surface target(px_create_offscreen(width, height, 1), px_destroy_offscreen);
        if (!target && i == 0) GTEST_SKIP() << "No offscreen GPU";
        ASSERT_TRUE(target);
        ASSERT_TRUE(px_offscreen_paint(target.get(), &scene));
        check_ranges(px_offscreen_pixels(target.get()));
    }
}

TEST(GlyphRangeTest, NestedMetalPaintPreservesOuterTextBatch) {
    auto outer = px_create_metal_offscreen(width, height, 1);
    if (!outer) GTEST_SKIP() << "No Metal device";
    auto inner = px_create_metal_offscreen(width, height, 1);
    ASSERT_TRUE(inner);
    GlyphRanges scene;
    scene.nested_target = inner.get();
    ASSERT_TRUE(outer->paint(&scene));
    check_ranges(outer->pixels());
    check_ranges(inner->pixels());
}

class SolidFill : public dummy_px_window_event_handler {
public:
    fcolor ink{1, 0, 0, 1};
    void paint(px_render_context* rc, rect area, const rect*, int) override {
        uint32_t pixel = 0;
        px_pixel_buffer buffer{&pixel, 1, 1, 1};
        EXPECT_FALSE(rc->get_buffer(&buffer));
        EXPECT_EQ(buffer.pixels, nullptr);
        rc->draw_rect(area, ink);
    }
};

TEST(RenderContextTest, GPUReadbackPublishesEachCompletedPaint) {
    using surface = std::unique_ptr<px_offscreen_t, decltype(&px_destroy_offscreen)>;
    surface target(px_create_offscreen(3, 2, 1), px_destroy_offscreen);
    if (!target) GTEST_SKIP() << "No offscreen GPU";
    EXPECT_EQ(px_offscreen_pixels(target.get()), nullptr);
    SolidFill scene;
    for (int pass = 0; pass < 3; ++pass) {
        const bool red = pass != 1;
        scene.ink = red ? fcolor{1, 0, 0, 1} : fcolor{0, 0, 1, 1};
        ASSERT_TRUE(px_offscreen_paint(target.get(), &scene));
        const auto* pixels = px_offscreen_pixels(target.get());
        ASSERT_NE(pixels, nullptr);
        for (int i = 0; i < 6; ++i) EXPECT_EQ(pixels[i], red ? 0xffff0000u : 0xff0000ffu);
    }
}

void write_custom_pixel(px_render_context* rc,
                        const void* first,
                        size_t first_size,
                        const void* second,
                        size_t second_size) {
    ASSERT_EQ(first_size, sizeof(int));
    ASSERT_EQ(second_size, sizeof(uint32_t));
    px_pixel_buffer buffer;
    ASSERT_TRUE(rc->get_buffer(&buffer));
    EXPECT_EQ(buffer.width, 2);
    EXPECT_EQ(buffer.height, 2);
    EXPECT_EQ(buffer.row_pixels, 4);
    buffer.pixels[buffer.row_pixels + *static_cast<const int*>(first)] =
        *static_cast<const uint32_t*>(second);
}

TEST(RenderContextTest, CustomDrawGetsBothPayloadsAndOriginalPaddedBuffer) {
    uint32_t pixels[8]{};
    skia_render_context rc({pixels, 2, 2, 4}, {0, 0, 2, 2}, 1);
    const int x = 1;
    const uint32_t ink = 0xff332211;
    rc.draw_custom({0, 0, 2, 2}, &x, sizeof(x), &ink, sizeof(ink), write_custom_pixel);
    EXPECT_EQ(pixels[5], ink);
    EXPECT_EQ(pixels[3], 0u);
}

}  // namespace
