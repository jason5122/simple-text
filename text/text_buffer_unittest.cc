#include "text/text_buffer.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

namespace text {

namespace {

// Build 4212's arm64 libc++ record, cross-checked against the writer and plugin serializer.
static_assert(sizeof(historic_position) == 0x18);
static_assert(offsetof(historic_position, pt) == 0);
static_assert(offsetof(historic_position, row) == 8);
static_assert(offsetof(historic_position, col) == 12);
static_assert(offsetof(historic_position, col_utf16) == 16);
static_assert(offsetof(historic_position, col_utf8) == 20);
static_assert(offsetof(text_change, a) == 0x00);
static_assert(offsetof(text_change, b) == 0x18);
static_assert(offsetof(text_change, len_utf16) == 0x30);
static_assert(offsetof(text_change, len_utf8) == 0x38);
static_assert(offsetof(text_change, str) == 0x40);
#if defined(__APPLE__) && defined(__arm64__)
static_assert(sizeof(text_change) == 0x58);
#endif

using Batch = std::vector<text_change>;

void record_edits(TextBuffer& buffer, std::vector<Batch>& batches) {
    buffer.addTextChangedCallback(&batches,
                                  [&batches](const Batch& batch) { batches.push_back(batch); });
}

}  // namespace

TEST(TextBufferTest, EditsReportPreEditCoordinatesAndRemovedLengths) {
    // The first line spans rope chunks, with a non-BMP scalar before and after the newline.
    TextBuffer buffer(std::string(256, 'x') + "😀\né😀Z\n終");
    std::vector<Batch> batches;
    record_edits(buffer, batches);

    buffer.replace(263, 269, "界\nX");  // Remove 😀Z and the newline, keeping 終.
    const historic_position begin{259, 1, 1, 1, 2};
    const historic_position end{262, 2, 0, 0, 0};
    EXPECT_EQ(batches, (std::vector<Batch>{{{begin, end, 4, 6, "界\nX"}}}));
    EXPECT_EQ(buffer.text().line(2), "X終");

    batches.clear();
    buffer.insert(260, "a");  // At the end of the first line, after 😀.
    const historic_position at{257, 0, 257, 258, 260};
    EXPECT_EQ(batches, (std::vector<Batch>{{{at, at, 0, 0, "a"}}}));
}

TEST(TextBufferTest, NestedActionsDeliverOneReplayableBatch) {
    TextBuffer buffer("é\nZ");
    std::vector<Batch> batches;
    record_edits(buffer, batches);
    buffer.beginAction();
    buffer.insert(0, "😀");
    buffer.beginAction();
    buffer.erase(4, 7);
    buffer.endAction();
    EXPECT_TRUE(batches.empty());
    buffer.insert(99, "!");
    buffer.endAction();

    const historic_position start{};
    const historic_position after_emoji{1, 0, 1, 2, 4};
    const historic_position before_z{3, 1, 0, 0, 0};
    const historic_position after_z{2, 0, 2, 3, 5};
    EXPECT_EQ(batches, (std::vector<Batch>{{{start, start, 0, 0, "😀"},
                                            {after_emoji, before_z, 2, 3, ""},
                                            {after_z, after_z, 0, 0, "!"}}}));
    EXPECT_EQ(buffer.text().str(), "😀Z!");
}

TEST(TextBufferTest, ClearReportsTheWholeOldDocumentAndEmptyEditsAreSilent) {
    TextBuffer buffer("a\n😀");
    std::vector<Batch> batches;
    record_edits(buffer, batches);
    buffer.insert(0, "");
    buffer.erase(2, 0);
    buffer.erase(99, 100);
    buffer.clear();
    buffer.clear();
    EXPECT_TRUE(buffer.text().empty());
    EXPECT_EQ(batches, (std::vector<Batch>{{{{}, {3, 1, 1, 2, 4}, 4, 6, ""}}}));
}

TEST(TextBufferTest, ClearRemovesEveryCallbackWithTheTag) {
    TextBuffer buffer("ab");
    std::vector<Batch> stays;
    std::vector<Batch> leaves;
    record_edits(buffer, stays);
    record_edits(buffer, leaves);
    record_edits(buffer, leaves);
    buffer.insert(0, "X");
    buffer.clearCallbacksByTag(&leaves);
    buffer.insert(0, "Y");
    EXPECT_EQ(stays.size(), 2u);
    EXPECT_EQ(leaves.size(), 2u);
}

TEST(TextBufferTest, EditsAndRegistrationChangesDuringDeliveryPreserveBatchOrder) {
    TextBuffer buffer("");
    std::vector<std::string> calls;
    int tag;
    buffer.addTextChangedCallback(&tag, [&](const Batch& batch) {
        buffer.clearCallbacksByTag(&tag);
        buffer.addTextChangedCallback(
            &tag, [&, label = std::make_unique<std::string>("new")](const Batch& next) {
                calls.push_back(*label + next.at(0).str);
            });
        buffer.insert(0, "Y");
        calls.push_back("first" + batch.at(0).str);
    });
    buffer.addTextChangedCallback(&tag, [](const Batch&) { ADD_FAILURE(); });
    buffer.addTextChangedCallback(
        &calls, [&](const Batch& batch) { calls.push_back("next" + batch.at(0).str); });
    buffer.insert(0, "X");
    EXPECT_EQ(calls, (std::vector<std::string>{"firstX", "nextX", "nextY", "newY"}));
}

}  // namespace text
