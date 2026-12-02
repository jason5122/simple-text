#include "px/px.h"
#include <CoreServices/CoreServices.h>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <sys/stat.h>

namespace {

// The stream watches the resolved path. Its client sees the spelling it registered,
// including any symlink that led to the directory.
struct directory_stream : std::enable_shared_from_this<directory_stream> {
    px_watch_callback notify;
    void* context;
    std::string logical;
    std::string resolved;
    FSEventStreamRef stream = nullptr;

    ~directory_stream() {
        if (stream) {
            FSEventStreamStop(stream);
            FSEventStreamInvalidate(stream);
            FSEventStreamRelease(stream);
        }
    }
};

}  // namespace

struct px_watch_t {
    px_watch_callback notify;
    void* context;
    std::map<std::string, std::shared_ptr<directory_stream>> directories;

    bool add(const char* path);
};

namespace {

void directory_changed(ConstFSEventStreamRef,
                       void* context,
                       size_t count,
                       void* paths,
                       const FSEventStreamEventFlags flags[],
                       const FSEventStreamEventId[]) {
    // The client can cancel the watch from inside notify, including during a nested run loop.
    auto dir = static_cast<directory_stream*>(context)->shared_from_this();
    const auto names = static_cast<char**>(paths);
    for (size_t i = 0; i < count && dir->notify; ++i) {
        std::string path(names[i]);
        if (path.ends_with('/')) path.pop_back();
        if (dir->logical != dir->resolved) {
            if (!path.starts_with(dir->resolved)) continue;
            path.replace(0, dir->resolved.size(), dir->logical);
        }
        dir->notify(path.c_str(), (flags[i] & kFSEventStreamEventFlagMustScanSubDirs) != 0,
                    dir->context);
    }
}

}  // namespace

bool px_watch_t::add(const char* path) {
    char resolved[PATH_MAX];
    struct stat info;
    if (!realpath(path, resolved) || stat(resolved, &info) != 0 || !S_ISDIR(info.st_mode))
        return false;
    auto existing = directories.find(path);
    if (existing != directories.end() && existing->second->resolved == resolved) return true;

    auto dir = std::make_shared<directory_stream>();
    dir->notify = notify;
    dir->context = context;
    dir->logical = path;
    dir->resolved = resolved;
    CFStringRef name = CFStringCreateWithCString(nullptr, resolved, kCFStringEncodingUTF8);
    if (!name) return false;
    const void* value = name;
    CFArrayRef paths = CFArrayCreate(nullptr, &value, 1, &kCFTypeArrayCallBacks);
    CFRelease(name);
    if (!paths) return false;
    FSEventStreamContext stream_context{0, dir.get(), nullptr, nullptr, nullptr};
    dir->stream =
        FSEventStreamCreate(nullptr, directory_changed, &stream_context, paths,
                            kFSEventStreamEventIdSinceNow, 0.1, kFSEventStreamCreateFlagNone);
    CFRelease(paths);
    if (!dir->stream) return false;
    // 4212 delivers events in the registering run loop's default mode.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    FSEventStreamScheduleWithRunLoop(dir->stream, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
#pragma clang diagnostic pop
    if (!FSEventStreamStart(dir->stream)) {
        FSEventStreamInvalidate(dir->stream);
        FSEventStreamRelease(dir->stream);
        dir->stream = nullptr;
        return false;
    }
    if (existing != directories.end()) existing->second->notify = nullptr;
    directories.insert_or_assign(dir->logical, dir);
    return true;
}

px_watch_t* px_watch_dir(const char* path, px_watch_callback notify, void* context) {
    if (!path || !*path || !notify) return nullptr;
    auto watch = std::make_unique<px_watch_t>();
    watch->notify = notify;
    watch->context = context;
    return watch->add(path) ? watch.release() : nullptr;
}

void px_watch_advise_subdir(px_watch_t* watch, const char* path, unsigned flags) {
    if (!watch || !path || !*path) return;
    if (flags == PX_WATCH_FLAGS_UNKNOWN) {
        struct stat info;
        if (lstat(path, &info) != 0 || !S_ISLNK(info.st_mode)) return;
    } else if (!(flags & PX_WATCH_SYMLINK)) {
        return;
    }
    watch->add(path);
}

void px_cancel_watch(px_watch_t* watch) {
    if (!watch) return;
    for (const auto& entry : watch->directories) entry.second->notify = nullptr;
    delete watch;
}
