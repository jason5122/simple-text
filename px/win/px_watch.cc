#include "base/strings.h"
#include "base/unicode.h"
#include "px/px.h"
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <windows.h>

namespace {

// Build 4200 accepts /C/project and /?server/share at the Win32 boundary.
std::u16string native_path(const char* path) {
    auto name = base::utf8_to_utf16(path);
    if (name.size() >= 2 && name[0] == u'/' && name[1] != u'/') {
        if (name[1] == u'?') {
            name[1] = u'/';
        } else {
            name[0] = name[1];
            name[1] = u':';
        }
    }
    std::replace(name.begin(), name.end(), u'/', u'\\');
    return name;
}

// One outstanding read per directory. The kernel passes the OVERLAPPED back to
// the registering thread when its message loop enters an alertable wait.
struct directory_stream : OVERLAPPED, std::enable_shared_from_this<directory_stream> {
    HANDLE handle = INVALID_HANDLE_VALUE;
    alignas(DWORD) BYTE buffer[16384];
    px_watch_callback notify;
    void* context;
    std::string path;
    std::shared_ptr<directory_stream> pending;
    BY_HANDLE_FILE_INFORMATION info{};
    std::set<std::string> changed;
    bool rescan = false;

    void deliver() {
        auto directories = std::exchange(changed, {});
        bool subtree = std::exchange(rescan, false);
        for (const auto& directory : directories) {
            if (!notify) break;
            notify(directory.c_str(), subtree, context);
        }
    }

    void close() {
        notify = nullptr;
        if (handle != INVALID_HANDLE_VALUE) {
            CancelIo(handle);
            CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
        }
    }

    bool read() {
        constexpr DWORD changes = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                  FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE |
                                  FILE_NOTIFY_CHANGE_LAST_WRITE;
        *static_cast<OVERLAPPED*>(this) = {};
        if (!ReadDirectoryChangesW(handle, buffer, sizeof(buffer), TRUE, changes, nullptr, this,
                                   completed))
            return false;
        // Cancellation also queues a completion. Keep its OVERLAPPED and buffer alive until then.
        pending = shared_from_this();
        return true;
    }

    static void CALLBACK completed(DWORD error, DWORD bytes, OVERLAPPED* request) {
        auto stream = std::move(static_cast<directory_stream*>(request)->pending);
        if (!stream->notify) return;
        const bool overflow = !bytes || error == ERROR_NOTIFY_ENUM_DIR;
        if (error && error != ERROR_NOTIFY_ENUM_DIR) return;
        bool first = stream->changed.empty();
        if (overflow) {
            stream->rescan = true;
            stream->changed.clear();
            stream->changed.insert(stream->path);
        } else if (!stream->rescan) {
            for (DWORD pos = 0; pos < bytes;) {
                auto* entry =
                    reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(stream->buffer + pos);
                std::wstring_view name(entry->FileName, entry->FileNameLength / sizeof(wchar_t));
                auto slash = name.rfind(L'\\');
                auto directory = stream->path;
                if (slash != name.npos && slash != 0) {
                    auto parent = base::utf16_to_utf8(base::wide_to_utf16(name.substr(0, slash)));
                    std::replace(parent.begin(), parent.end(), '\\', '/');
                    directory += '/';
                    directory += parent;
                }
                stream->changed.insert(std::move(directory));
                if (!entry->NextEntryOffset) break;
                pos += entry->NextEntryOffset;
            }
        }
        if (!stream->read()) {
            stream->rescan = true;
            stream->changed.clear();
            stream->changed.insert(stream->path);
        }
        if (first) px_set_timeout([stream] { stream->deliver(); }, 100);
    }
};

}  // namespace

struct px_watch_t {
    px_watch_callback notify;
    void* context;
    std::map<std::string, std::shared_ptr<directory_stream>> streams;

    bool add(const char* path) {
        auto stream = std::make_shared<directory_stream>();
        stream->path = path;
        stream->notify = notify;
        stream->context = context;
        stream->handle =
            CreateFileW(base::as_wcstr(native_path(path)), FILE_LIST_DIRECTORY,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (stream->handle == INVALID_HANDLE_VALUE) return false;
        if (!GetFileInformationByHandle(stream->handle, &stream->info) ||
            !(stream->info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            stream->close();
            return false;
        }
        auto existing = streams.find(path);
        if (existing != streams.end()) {
            const auto& old_info = existing->second->info;
            const auto& new_info = stream->info;
            if (old_info.dwVolumeSerialNumber == new_info.dwVolumeSerialNumber &&
                old_info.nFileIndexHigh == new_info.nFileIndexHigh &&
                old_info.nFileIndexLow == new_info.nFileIndexLow && existing->second->pending) {
                stream->close();
                return true;
            }
        }
        if (!stream->read()) {
            stream->close();
            return false;
        }
        if (existing != streams.end()) existing->second->close();
        streams.insert_or_assign(path, std::move(stream));
        return true;
    }
};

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
        DWORD attributes = GetFileAttributesW(base::as_wcstr(native_path(path)));
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return;
    } else if (!(flags & PX_WATCH_SYMLINK)) return;
    watch->add(path);
}

void px_cancel_watch(px_watch_t* watch) {
    if (!watch) return;
    for (const auto& [_, stream] : watch->streams) stream->close();
    delete watch;
}
