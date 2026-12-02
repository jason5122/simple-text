#include "px/px.h"
#include <dirent.h>
#include <fstream>
#include <glib.h>
#include <gtest/gtest.h>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

struct KernelWatches {
    int instances = 0;
    int directories = 0;
};

// Count the kernel objects separately: two fds watching the same inode consume two watches.
KernelWatches kernel_watches() {
    KernelWatches counts;
    DIR* fds = opendir("/proc/self/fd");
    EXPECT_NE(fds, nullptr);
    if (!fds) return counts;
    while (auto* entry = readdir(fds)) {
        char target[64];
        auto size = readlinkat(dirfd(fds), entry->d_name, target, sizeof(target));
        if (size <= 0 ||
            std::string_view(target, static_cast<size_t>(size)) != "anon_inode:inotify")
            continue;
        ++counts.instances;
        std::ifstream info(std::string("/proc/self/fdinfo/") + entry->d_name);
        for (std::string line; std::getline(info, line);) {
            if (line.starts_with("inotify wd:")) ++counts.directories;
        }
    }
    closedir(fds);
    return counts;
}

struct Subscriber {
    px_watch_t* watch = nullptr;
    std::vector<std::string> paths;
    bool cancel_on_event = false;
    ~Subscriber() { px_cancel_watch(watch); }

    static void receive(const char* path, bool, void* data) {
        auto& subscriber = *static_cast<Subscriber*>(data);
        subscriber.paths.emplace_back(path);
        if (subscriber.cancel_on_event) px_cancel_watch(std::exchange(subscriber.watch, nullptr));
    }

    bool wait_for(size_t count, GMainContext* context = nullptr) {
        auto deadline = g_get_monotonic_time() + 3 * G_TIME_SPAN_SECOND;
        while (paths.size() < count && g_get_monotonic_time() < deadline) {
            g_main_context_iteration(context, false);
            g_usleep(1000);
        }
        return paths.size() >= count;
    }
};

class InotifyTest : public testing::Test {
protected:
    std::string root;

    void SetUp() override {
        std::string pattern = testing::TempDir() + "px-inotify-XXXXXX";
        ASSERT_NE(mkdtemp(pattern.data()), nullptr);
        root = pattern;
        ASSERT_EQ(symlink(".", (root + "/alias").c_str()), 0);
    }

    void TearDown() override {
        if (root.empty()) return;
        unlink((root + "/note").c_str());
        unlink((root + "/alias").c_str());
        EXPECT_EQ(rmdir(root.c_str()), 0);
    }
};

TEST_F(InotifyTest, SharesKernelWatchAndPreservesIndependentAliasesAndCancellation) {
    auto baseline = kernel_watches();
    Subscriber direct, alias;
    direct.watch = px_watch_dir(root.c_str(), Subscriber::receive, &direct);
    auto link = root + "/alias/./";
    alias.watch = px_watch_dir(link.c_str(), Subscriber::receive, &alias);
    ASSERT_NE(direct.watch, nullptr);
    ASSERT_NE(alias.watch, nullptr);
    auto shared = kernel_watches();
    EXPECT_EQ(shared.instances, baseline.instances + 1);
    EXPECT_EQ(shared.directories, baseline.directories + 1);

    direct.cancel_on_event = true;
    std::ofstream(root + "/note") << "first";
    ASSERT_TRUE(direct.wait_for(1));
    ASSERT_TRUE(alias.wait_for(1));
    EXPECT_EQ(direct.paths.front(), root);
    EXPECT_EQ(alias.paths.front(), link);

    std::ofstream(root + "/note") << "second";
    ASSERT_TRUE(alias.wait_for(2));
    EXPECT_EQ(alias.paths.back(), link);
    EXPECT_EQ(direct.paths.size(), 1u);
    px_cancel_watch(std::exchange(alias.watch, nullptr));
    auto finished = kernel_watches();
    EXPECT_EQ(finished.instances, baseline.instances);
    EXPECT_EQ(finished.directories, baseline.directories);
}

TEST_F(InotifyTest, DeliversOnEachRegisteringMainContext) {
    Subscriber first, second;
    first.watch = px_watch_dir(root.c_str(), Subscriber::receive, &first);
    auto* other = g_main_context_new();
    g_main_context_push_thread_default(other);
    second.watch = px_watch_dir(root.c_str(), Subscriber::receive, &second);
    g_main_context_pop_thread_default(other);
    // The watch owns a context reference through its inotify source.
    g_main_context_unref(other);
    ASSERT_NE(first.watch, nullptr);
    ASSERT_NE(second.watch, nullptr);

    std::ofstream(root + "/note") << "changed";
    ASSERT_TRUE(first.wait_for(1));
    EXPECT_TRUE(second.paths.empty());
    ASSERT_TRUE(second.wait_for(1, other));
    EXPECT_EQ(second.paths.front(), root);
}

}  // namespace
