#include "px/px.h"
#include "px/px_internal.h"

#include <gtest/gtest.h>
#include <memory>
#include <vector>

TEST(PostEventCallbacksTest, DrainsMoveOnlyCallbacksInOrderIncludingNewlyQueuedWork) {
    std::vector<int> calls;
    px_callback_after_event([&calls, value = std::make_unique<int>(1)] {
        calls.push_back(*value);
        px_callback_after_event([&calls] { calls.push_back(3); });
    });
    px_callback_after_event([&calls] { calls.push_back(2); });

    EXPECT_TRUE(calls.empty());
    dispatch_post_event_callbacks();
    EXPECT_EQ(calls, (std::vector<int>{1, 2, 3}));
    dispatch_post_event_callbacks();
    EXPECT_EQ(calls.size(), 3u);
}

TEST(DirtyRectsTest, ClipsInOrderAndCoalescesOnlyWhenNeeded) {
    const rect bounds{0, 0, 100, 100};
    std::vector<rect> regions{{-4, 1, 8, 2}, {200, 0, 3, 3}, {80, 10, 40, 10}};
    const rect total = px_normalize_dirty_rects(regions, bounds);
    ASSERT_EQ(regions.size(), 2u);
    EXPECT_EQ(regions[0].x, 0);
    EXPECT_EQ(regions[0].w, 4);
    EXPECT_EQ(regions[1].right(), 100);
    EXPECT_EQ(total.y, 1);
    EXPECT_EQ(total.bottom(), 20);
    px_normalize_dirty_rects(regions, bounds, false);
    ASSERT_EQ(regions.size(), 1u);
    EXPECT_EQ(regions.front().w, 100);

    regions.assign(128, {2, 3, 4, 5});
    px_normalize_dirty_rects(regions, bounds);
    EXPECT_EQ(regions.size(), 128u);
    regions.push_back({3, 4, 5, 6});
    px_normalize_dirty_rects(regions, bounds);
    ASSERT_EQ(regions.size(), 1u);
    EXPECT_EQ(regions.front().right(), 8);
    EXPECT_EQ(regions.front().bottom(), 10);
}

TEST(CursorRegionsTest, CombinesResizeDirectionsAndFallsBackOutsideHalfOpenEdges) {
    class Handler : public dummy_px_window_event_handler {
    public:
        px_cursor_t calculate_cursor(vec2) override {
            ++calls;
            return PX_CURSOR_POINTING_HAND;
        }
        int calls = 0;
    } handler;

    px_cursor_regions regions;
    px_tracking_rect_t rects[] = {{{0, 0, 20, 20}, PX_CURSOR_RESIZE_LEFT},
                                  {{10, 0, 20, 20}, PX_CURSOR_RESIZE_RIGHT},
                                  {{10, 0, 10, 10}, PX_CURSOR_IBEAM},
                                  {{40, 0, 10, 10}, PX_CURSOR_ARROW}};
    regions.set(rects, 4);
    rects[0].cursor = PX_CURSOR_ARROW;
    EXPECT_EQ(regions.cursor_at({0, 0}, handler), PX_CURSOR_RESIZE_LEFT);
    EXPECT_EQ(regions.cursor_at({10, 0}, handler), PX_CURSOR_RESIZE_LEFT_RIGHT);
    EXPECT_EQ(regions.cursor_at({20, 0}, handler), PX_CURSOR_RESIZE_RIGHT);
    EXPECT_EQ(regions.cursor_at({40, 0}, handler), PX_CURSOR_ARROW);
    EXPECT_EQ(handler.calls, 0);
    EXPECT_EQ(regions.cursor_at({10, 20}, handler), PX_CURSOR_POINTING_HAND);
    regions.set(nullptr, 0);
    EXPECT_EQ(regions.cursor_at({0, 0}, handler), PX_CURSOR_POINTING_HAND);
    EXPECT_EQ(handler.calls, 2);
}
