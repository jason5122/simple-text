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
