#include "base/memory/ref_counted.h"
#include "px/px.h"
#include <cerrno>
#include <glib-unix.h>
#include <map>
#include <set>
#include <string>
#include <sys/inotify.h>
#include <unistd.h>

namespace {

struct inotify_loop {
    explicit inotify_loop(GMainContext* context) : context(g_main_context_ref(context)) {
        if (fd < 0) return;
        source = g_unix_fd_source_new(fd, G_IO_IN);
        g_source_set_callback(source, G_SOURCE_FUNC(readable), this, nullptr);
        g_source_attach(source, context);
    }

    ~inotify_loop() {
        if (source) {
            g_source_destroy(source);
            g_source_unref(source);
        }
        if (fd >= 0) close(fd);
        g_main_context_unref(context);
    }

    void unsubscribe(int wd, px_watch_t* watch) {
        auto it = subscribers.find(wd);
        it->second.erase(watch);
        if (it->second.empty()) {
            inotify_rm_watch(fd, wd);
            subscribers.erase(it);
        }
    }

    static gboolean readable(gint fd, GIOCondition, gpointer data);

    GMainContext* context;
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    GSource* source = nullptr;
    size_t handles = 0;
    std::map<int, std::set<px_watch_t*>> subscribers;
};

// Registration and callbacks belong to the same thread and main context.
thread_local std::map<GMainContext*, inotify_loop> loops;

}  // namespace

struct px_watch_t : base::RefCounted<px_watch_t> {
    explicit px_watch_t(inotify_loop& loop) : loop(loop) { ++loop.handles; }

    inotify_loop& loop;
    GSource* timer = nullptr;
    std::set<int> pending;
    px_watch_callback notify;
    void* context;

    // inotify shares a descriptor between all names for the same inode.
    std::map<int, std::set<std::string>> directories;

    ~px_watch_t() {
        if (timer) {
            g_source_destroy(timer);
            g_source_unref(timer);
        }
        for (const auto& [wd, dir] : directories) loop.unsubscribe(wd, this);
        if (--loop.handles == 0) loops.erase(loop.context);
    }

    bool add(const std::string& path) {
        constexpr auto changes =
            IN_MODIFY | IN_ATTRIB | IN_MOVED_FROM | IN_MOVED_TO | IN_CREATE | IN_DELETE;
        int wd = inotify_add_watch(loop.fd, path.c_str(), changes | IN_ONLYDIR);
        if (wd < 0) return false;
        directories[wd].insert(path);
        loop.subscribers[wd].insert(this);
        return true;
    }

    void schedule_delivery() {
        if (timer || !notify) return;
        timer = g_timeout_source_new(100);
        g_source_set_callback(timer, deliver, this, nullptr);
        g_source_attach(timer, loop.context);
    }

    static gboolean deliver(gpointer data) {
        // A callback can release the caller's reference or enter a nested event loop.
        scoped_refptr<px_watch_t> watch(static_cast<px_watch_t*>(data));
        g_source_unref(std::exchange(watch->timer, nullptr));
        auto pending = std::exchange(watch->pending, {});
        for (int wd : pending) {
            auto dir = watch->directories.find(wd);
            if (dir == watch->directories.end()) continue;
            const auto names = dir->second;
            for (const auto& name : names) {
                if (!watch->notify) return G_SOURCE_REMOVE;
                watch->notify(name.c_str(), false, watch->context);
            }
        }
        return G_SOURCE_REMOVE;
    }
};

gboolean inotify_loop::readable(gint fd, GIOCondition, gpointer data) {
    auto& loop = *static_cast<inotify_loop*>(data);
    alignas(inotify_event) char buffer[65536];
    ssize_t size;
    do {
        size = read(fd, buffer, sizeof(buffer));
    } while (size < 0 && errno == EINTR);
    if (size < 0 && errno == EAGAIN) return G_SOURCE_CONTINUE;
    if (size <= 0) return G_SOURCE_REMOVE;
    for (ssize_t pos = 0; pos < size;) {
        const auto& event = *reinterpret_cast<const inotify_event*>(buffer + pos);
        pos += static_cast<ssize_t>(sizeof(event) + event.len);
        auto it = loop.subscribers.find(event.wd);
        if (it == loop.subscribers.end()) continue;
        if (event.mask & IN_IGNORED) {
            for (auto* watch : it->second) {
                watch->directories.erase(event.wd);
                watch->pending.erase(event.wd);
            }
            loop.subscribers.erase(it);
            continue;
        }
        for (auto* watch : it->second) {
            watch->pending.insert(event.wd);
            watch->schedule_delivery();
        }
    }
    return G_SOURCE_CONTINUE;
}

px_watch_t* px_watch_dir(const char* path, px_watch_callback notify, void* context) {
    if (!path || !*path || !notify) return nullptr;
    auto* main_context = g_main_context_get_thread_default();
    if (!main_context) main_context = g_main_context_default();
    auto& loop = loops.try_emplace(main_context, main_context).first->second;
    auto watch = base::MakeRefCounted<px_watch_t>(loop);
    if (loop.fd < 0 || !watch->add(path)) return nullptr;
    watch->notify = notify;
    watch->context = context;
    return watch.release();
}

void px_watch_advise_subdir(px_watch_t* watch, const char* path, unsigned) {
    if (watch && path && *path) watch->add(path);
}

void px_cancel_watch(px_watch_t* watch) {
    if (!watch) return;
    watch->notify = nullptr;
    if (watch->timer) g_source_destroy(watch->timer);
    watch->Release();
}
