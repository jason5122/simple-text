#include "base/function.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace base {
namespace {

static_assert(sizeof(function<void()>) == 4 * sizeof(void*));
static_assert(sizeof(function<void() &&>) == sizeof(function<void()>));
static_assert(sizeof(copyable_function<void()>) == sizeof(function<void()>));
static_assert(sizeof(function_ref<void()>) == 2 * sizeof(void*));
static_assert(std::is_trivially_copyable_v<function_ref<void()>>);
static_assert(!std::is_copy_constructible_v<function<void()>>);
static_assert(!std::is_invocable_v<function<void() &&>&>);

int square(int value) { return value * value; }

TEST(FunctionTest, AssignsAndMovesCallbacks) {
    function<int(int)> callback;
    EXPECT_FALSE(callback);

    callback = &square;
    EXPECT_EQ(callback(3), 9);

    callback = [offset = std::make_unique<int>(5)](int value) { return value + *offset; };
    function<int(int)> moved = std::move(callback);
    EXPECT_FALSE(callback);
    EXPECT_EQ(moved(3), 8);

    callback = std::move(moved);
    EXPECT_FALSE(moved);
    EXPECT_EQ(callback(4), 9);
}

TEST(FunctionTest, ConstWrapperCanInvokeMutableCaptureRepeatedly) {
    const function<int()> next = [n = 0]() mutable { return ++n; };
    EXPECT_EQ(next(), 1);
    EXPECT_EQ(next(), 2);
}

bool capture_is_inline(const function<const void*()>& callback) {
    const auto begin = reinterpret_cast<std::uintptr_t>(&callback);
    const auto address = reinterpret_cast<std::uintptr_t>(callback());
    return address >= begin && address - begin < sizeof(callback);
}

TEST(FunctionTest, StoresSmallCapturesInlineAndLargeCapturesOnTheHeap) {
    const function<const void*()> small = [data = std::array<void*, 3>{}] { return data.data(); };
    const function<const void*()> large = [data = std::array<void*, 4>{}] { return data.data(); };
    EXPECT_TRUE(capture_is_inline(small));
    EXPECT_FALSE(capture_is_inline(large));
}

TEST(FunctionTest, OneShotCallbackReleasesItsCaptureWhenInvoked) {
    auto value = std::make_shared<int>(42);
    std::weak_ptr<int> observer = value;
    function<int() &&> once = [value = std::move(value)] { return *value; };

    ASSERT_FALSE(observer.expired());
    EXPECT_EQ(std::move(once)(), 42);
    EXPECT_FALSE(once);
    EXPECT_TRUE(observer.expired());
}

TEST(FunctionTest, QueuesOneShotCallbacksForLater) {
    std::vector<int> results;
    std::vector<function<void() &&>> pending;
    for (int i = 0; i < 3; ++i) {
        pending.emplace_back([&results, i] { results.push_back(i); });
    }
    EXPECT_TRUE(results.empty());
    for (auto& callback : pending) {
        std::move(callback)();
    }
    EXPECT_EQ(results, (std::vector<int>{0, 1, 2}));
}

TEST(CopyableFunctionTest, CopiesHaveIndependentState) {
    copyable_function<int()> next = [n = 0]() mutable { return ++n; };
    EXPECT_EQ(next(), 1);

    auto copy = next;
    EXPECT_EQ(next(), 2);
    EXPECT_EQ(next(), 3);
    EXPECT_EQ(copy(), 2);

    copy = next;
    EXPECT_EQ(copy(), 4);
    EXPECT_EQ(next(), 4);
}

int apply_twice(function_ref<int(int)> step, int value) { return step(step(value)); }

TEST(FunctionRefTest, BorrowsAFunctionOrCallableForTheDurationOfACall) {
    EXPECT_EQ(apply_twice(square, 2), 16);

    auto step = [n = 0](int value) mutable { return value + ++n; };
    EXPECT_EQ(apply_twice(step, 10), 13);
    EXPECT_EQ(step(0), 3);
    EXPECT_EQ(
        apply_twice([delta = std::make_unique<int>(2)](int value) { return value + *delta; }, 5),
        9);
}

}  // namespace
}  // namespace base
