#include "px/px.h"
#include <CoreFoundation/CoreFoundation.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <gtest/gtest.h>
#include <removefile.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

class DirectoryWatchTest : public testing::Test {
protected:
    void SetUp() override {
        std::string pattern = testing::TempDir() + "px-watch-XXXXXX";
        ASSERT_NE(mkdtemp(pattern.data()), nullptr);
        temporary = pattern;
        root = temporary + "/project";
        ASSERT_EQ(mkdir(root.c_str(), 0700), 0);
    }

    void TearDown() override {
        px_cancel_watch(watch);
        if (!temporary.empty())
            EXPECT_EQ(removefile(temporary.c_str(), nullptr, REMOVEFILE_RECURSIVE), 0);
    }

    static void receive(const char* path, bool, void* context) {
        auto& test = *static_cast<DirectoryWatchTest*>(context);
        test.events.emplace_back(path);
        if (test.cancel_at == path) px_cancel_watch(std::exchange(test.watch, nullptr));
    }

    bool wait_for(std::string_view path) {
        const auto deadline = CFAbsoluteTimeGetCurrent() + 5;
        while (std::find(events.begin(), events.end(), path) == events.end()) {
            if (CFAbsoluteTimeGetCurrent() >= deadline) return false;
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
        }
        return true;
    }

    std::string temporary;
    std::string root;
    std::string cancel_at;
    px_watch_t* watch = nullptr;
    std::vector<std::string> events;
};

TEST_F(DirectoryWatchTest, RejectsMissingDirectoryAndRegularFile) {
    const auto file = root + "/note";
    EXPECT_EQ(px_watch_dir(file.c_str(), receive, this), nullptr);
    std::ofstream(file) << "text";
    EXPECT_EQ(px_watch_dir(file.c_str(), receive, this), nullptr);
    EXPECT_EQ(px_watch_dir(root.c_str(), nullptr, this), nullptr);
}

TEST_F(DirectoryWatchTest, AdvisedSymlinkReportsLogicalDirectoryAndCanCancelInCallback) {
    const auto target = temporary + "/external";
    const auto nested = target + "/nested";
    ASSERT_EQ(mkdir(target.c_str(), 0700), 0);
    ASSERT_EQ(mkdir(nested.c_str(), 0700), 0);
    const auto link = root + "/linked";
    ASSERT_EQ(symlink(target.c_str(), link.c_str()), 0);
    watch = px_watch_dir(root.c_str(), receive, this);
    if (!watch) GTEST_SKIP() << "FSEvents stream unavailable";
    px_watch_advise_subdir(watch, link.c_str());
    px_watch_advise_subdir(watch, link.c_str(), PX_WATCH_SYMLINK);
    cancel_at = link + "/nested";
    std::ofstream(nested + "/note") << "changed";
    ASSERT_TRUE(wait_for(cancel_at));
    EXPECT_EQ(watch, nullptr);
    const size_t count = events.size();
    std::ofstream(nested + "/second") << "after cancellation";
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.3, false);
    EXPECT_EQ(events.size(), count);
}

TEST_F(DirectoryWatchTest, PreservesRegisteredSpellingInDescendantEvents) {
    const auto nested = root + "/nested";
    ASSERT_EQ(mkdir(nested.c_str(), 0700), 0);
    const auto spelling = root + "/./";
    watch = px_watch_dir(spelling.c_str(), receive, this);
    if (!watch) GTEST_SKIP() << "FSEvents stream unavailable";
    std::ofstream(nested + "/note") << "changed";
    EXPECT_TRUE(wait_for(spelling + "/nested"));
}

}  // namespace
