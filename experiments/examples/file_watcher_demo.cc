#include "build/build_config.h"
#include "px/px.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#if BUILDFLAG(IS_MAC)
#include <CoreFoundation/CoreFoundation.h>
#elif BUILDFLAG(IS_LINUX)
#include <glib.h>
#endif
#if BUILDFLAG(IS_WIN)
#include "base/strings.h"
#include "base/unicode.h"
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

void print_event(const char* action, const char* path) { std::printf("%s\t%s\n", action, path); }

std::string child_path(const std::string& directory, const std::string& name) {
    return directory.ends_with('/') ? directory + name : directory + '/' + name;
}

struct FileInfo {
    unsigned type;
    uint64_t size;
    int64_t timestamp;
    long nanoseconds;
    uint64_t directory_id;
    bool operator==(const FileInfo&) const = default;
};
using Listing = std::map<std::string, FileInfo>;

#if BUILDFLAG(IS_WIN)
constexpr unsigned directory_type = FILE_ATTRIBUTE_DIRECTORY;
bool is_directory(const std::string& path) {
    DWORD attrs = GetFileAttributesW(base::as_wcstr(base::utf8_to_utf16(path)));
    return attrs != INVALID_FILE_ATTRIBUTES &&
           (attrs & (directory_type | FILE_ATTRIBUTE_REPARSE_POINT)) == directory_type;
}

std::error_code list_directory(const std::string& path, Listing& current) {
    WIN32_FIND_DATAW entry;
    auto pattern = base::utf8_to_utf16(child_path(path, "*"));
    HANDLE search = FindFirstFileW(base::as_wcstr(pattern), &entry);
    if (search == INVALID_HANDLE_VALUE) {
        auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) return {};
        return {static_cast<int>(error), std::system_category()};
    }
    do {
        std::wstring_view name(entry.cFileName);
        if (name == L"." || name == L"..") continue;
        unsigned type = entry.dwFileAttributes & (directory_type | FILE_ATTRIBUTE_REPARSE_POINT);
        uint64_t size = (uint64_t{entry.nFileSizeHigh} << 32) | entry.nFileSizeLow;
        uint64_t modified = (uint64_t{entry.ftLastWriteTime.dwHighDateTime} << 32) |
                            entry.ftLastWriteTime.dwLowDateTime;
        current.emplace(base::utf16_to_utf8(base::wide_to_utf16(name)),
                        FileInfo{type, size, static_cast<int64_t>(modified), 0, 0});
    } while (FindNextFileW(search, &entry));
    auto error = GetLastError();
    FindClose(search);
    if (error == ERROR_NO_MORE_FILES) return {};
    return {static_cast<int>(error), std::system_category()};
}
#else
constexpr unsigned directory_type = S_IFDIR;
bool is_directory(const std::string& path) {
    struct stat info;
    return lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

std::error_code list_directory(const std::string& path, Listing& current) {
    DIR* dir = opendir(path.c_str());
    if (!dir) return {errno, std::generic_category()};
    int error = 0;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(dir);
        if (!entry) {
            error = errno;
            break;
        }
        std::string_view name(entry->d_name);
        if (name == "." || name == "..") continue;
        struct stat st;
        if (fstatat(dirfd(dir), entry->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0) {
#if BUILDFLAG(IS_MAC)
            auto modified = st.st_mtimespec;
#else
            auto modified = st.st_mtim;
#endif
            current.emplace(name,
                            FileInfo{static_cast<unsigned>(st.st_mode & S_IFMT),
                                     static_cast<uint64_t>(st.st_size), modified.tv_sec,
                                     modified.tv_nsec,
                                     S_ISDIR(st.st_mode) ? static_cast<uint64_t>(st.st_ino) : 0});
        } else if (errno != ENOENT) {
            error = errno;
            break;
        }
    }
    closedir(dir);
    return {error, std::generic_category()};
}
#endif

// Cache immediate children per directory. An ordinary notification only needs one listing.
// A newly discovered directory or a subtree-rescan notification also needs its descendants.
struct FileList {
    bool report = false;
    std::string root;
    px_watch_t* watch = nullptr;
    std::map<std::string, Listing> directories;

    void remove(const std::string& path) {
        auto dir = directories.find(path);
        if (dir != directories.end()) {
            for (const auto& [name, info] : dir->second) remove(child_path(path, name));
            directories.erase(dir);
        }
        if (report) print_event("deleted", path.c_str());
    }

    bool scan(const std::string& path, bool subtree) {
        Listing current;
        if (path != root) px_watch_advise_subdir(watch, path.c_str(), 0);
        if (auto error = list_directory(path, current)) {
            std::fprintf(stderr, "Could not scan %s: %s\n", path.c_str(), error.message().c_str());
            return false;
        }

        auto& previous = directories[path];
        for (const auto& [name, old] : previous) {
            auto now = current.find(name);
            if (now == current.end() || now->second.type != old.type ||
                now->second.directory_id != old.directory_id)
                remove(child_path(path, name));
        }
        for (const auto& [name, now] : current) {
            auto old = previous.find(name);
            bool added = old == previous.end() || old->second.type != now.type ||
                         old->second.directory_id != now.directory_id;
            const auto child = child_path(path, name);
            if (added && report) print_event("added", child.c_str());
            if (now.type == directory_type) {
                if (subtree || added || now != old->second || !directories.contains(child))
                    scan(child, true);
            } else if (!added && report && now != old->second) {
                print_event("modified", child.c_str());
            }
        }
        previous = std::move(current);
        return true;
    }
};

void directory_changed(const char* directory, bool subtree, void* context) {
    auto& files = *static_cast<FileList*>(context);
    std::string path(directory);
    if (path.empty()) path = files.root;
#if BUILDFLAG(IS_WIN)
    if (files.root.ends_with('/') && path.starts_with(files.root + '/'))
        path.erase(files.root.size(), 1);
#endif
    print_event(subtree ? "rescan-subtree" : "changed", path.c_str());
    // A notification can name a directory that moved or disappeared before delivery.
    // Its nearest known parent can reconcile the old and new names.
    while (path != files.root) {
        if (files.directories.contains(path) && is_directory(path)) break;
        auto slash = path.rfind('/');
        if (slash == path.npos || path.size() <= files.root.size()) break;
        path.resize(std::max(slash, files.root.size()));
    }
    files.scan(path, subtree);
    std::fflush(stdout);
}

}  // namespace

#if BUILDFLAG(IS_WIN)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 2) {
        std::fprintf(stderr, "Usage: file_watcher_demo <directory>\n");
        return 2;
    }
#if BUILDFLAG(IS_WIN)
    SetConsoleOutputCP(CP_UTF8);
    auto argument = base::utf16_to_utf8(base::wide_to_utf16(argv[1]));
    const char* directory = argument.c_str();
#else
    const char* directory = argv[1];
#endif
    FileList files;
#if BUILDFLAG(IS_WIN)
    DWORD size = GetFullPathNameW(argv[1], 0, nullptr, nullptr);
    std::wstring full(size, L'\0');
    DWORD used = GetFullPathNameW(argv[1], size, full.data(), nullptr);
    if (used && used < size) {
        full.resize(used);
        files.root = base::utf16_to_utf8(base::wide_to_utf16(full));
        std::replace(files.root.begin(), files.root.end(), '\\', '/');
        while (files.root.size() > 1 && files.root.ends_with('/') &&
               files.root[files.root.size() - 2] != ':')
            files.root.pop_back();
    }
#else
    if (*directory == '/') {
        files.root = directory;
    } else if (*directory) {
        char cwd[PATH_MAX];
        if (getcwd(cwd, sizeof(cwd))) files.root = child_path(cwd, directory);
    }
    while (files.root.size() > 1 && (files.root.ends_with('/') || files.root.ends_with("/.")))
        files.root.pop_back();
#endif
    if (files.root.empty()) {
        std::fprintf(stderr, "Could not resolve directory '%s'\n", directory);
        return 1;
    }

    files.watch = px_watch_dir(files.root.c_str(), directory_changed, &files);
    if (!files.watch) {
        std::fprintf(stderr, "Could not watch directory '%s'\n", directory);
        return 1;
    }
    // Start the stream before taking the baseline so changes during the scan are queued.
    if (!files.scan(files.root, true)) {
        px_cancel_watch(files.watch);
        return 1;
    }
    files.report = true;
    std::fprintf(stderr, "Watching %s (Ctrl-C to stop)\n", directory);
    std::fflush(stderr);
#if BUILDFLAG(IS_MAC)
    CFRunLoopRun();
#elif BUILDFLAG(IS_LINUX)
    auto* loop = g_main_loop_new(nullptr, false);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);
#else
px_run_event_loop();
#endif
    px_cancel_watch(files.watch);
    return 0;
}
