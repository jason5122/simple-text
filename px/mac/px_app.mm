// Process-level half of the Cocoa backend: PXApplication, PXApplicationDelegate, the event loop,
// timers, and the small odds and ends of the flat API that are not per-window.
//
// ST's shape, from the binary: PXApplication overrides exactly one method (terminate:), and
// PXApplicationDelegate implements application:openFile:, application:openFiles:,
// applicationDidFinishLaunching:, applicationDockMenu:, applicationOpenUntitledFile:,
// applicationShouldTerminate:, osAppearanceChanged: and scrollBarStyleChanged:. Each one adapts an
// AppKit callback onto px_application_event_handler and does nothing else.

#include "px/mac/px_mac_private.h"
#include <mach/mach_time.h>
#include <vector>

namespace {

void build_main_menu(const char* app_name) {
    NSString* name = app_name ? @(app_name) : @"px";

    NSMenu* main_menu = [[NSMenu alloc] initWithTitle:@""];
    NSMenuItem* app_item = [[NSMenuItem alloc] initWithTitle:@"" action:nil keyEquivalent:@""];
    [main_menu addItem:app_item];

    NSMenu* app_menu = [[NSMenu alloc] initWithTitle:name];
    [app_menu addItemWithTitle:[@"About " stringByAppendingString:name]
                        action:@selector(orderFrontStandardAboutPanel:)
                 keyEquivalent:@""];
    [app_menu addItem:[NSMenuItem separatorItem]];
    [app_menu addItemWithTitle:[@"Hide " stringByAppendingString:name]
                        action:@selector(hide:)
                 keyEquivalent:@"h"];
    [app_menu addItemWithTitle:@"Hide Others"
                        action:@selector(hideOtherApplications:)
                 keyEquivalent:@""];
    [app_menu addItem:[NSMenuItem separatorItem]];
    [app_menu addItemWithTitle:[@"Quit " stringByAppendingString:name]
                        action:@selector(terminate:)
                 keyEquivalent:@"q"];
    app_item.submenu = app_menu;

    NSApp.mainMenu = main_menu;
}

}  // namespace

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// PXApplication
// ─────────────────────────────────────────────────────────────────────────────────────────────────

@interface PXApplication : NSApplication
@end

@implementation PXApplication

// The only override ST makes. Quit has to be interceptable, or an editor cannot prompt about
// unsaved buffers; routing through applicationShouldTerminate: keeps the decision in one place.
- (void)terminate:(id)sender {
    if ([self.delegate applicationShouldTerminate:self] == NSTerminateNow) {
        px_exit_event_loop();
    }
}

@end

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// PXApplicationDelegate
// ─────────────────────────────────────────────────────────────────────────────────────────────────

@interface PXApplicationDelegate : NSObject <NSApplicationDelegate> {
    BOOL _launched;
}
@end

@implementation PXApplicationDelegate

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    _launched = YES;
}

- (BOOL)application:(NSApplication*)application openFile:(NSString*)filename {
    const char* path = filename.UTF8String;
    px_application_handler().open_files(&path, 1);
    return YES;
}

- (void)application:(NSApplication*)application openFiles:(NSArray<NSString*>*)filenames {
    std::vector<const char*> paths;
    paths.reserve(filenames.count);
    for (NSString* filename in filenames) {
        paths.push_back(filename.UTF8String);
    }
    px_application_handler().open_files(paths.data(), static_cast<int>(paths.size()));
    [application replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

- (BOOL)applicationOpenUntitledFile:(NSApplication*)application {
    // The editor creates its initial window during startup. Later Dock reopens can request one.
    if (_launched) {
        px_application_handler().new_file();
    }
    return YES;
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)application {
    const bool immediate = px_application_handler().can_quit_without_prompt();
    px_application_handler().try_quit([immediate](bool approved) {
        if (approved && !immediate) px_exit_event_loop();
    });
    return immediate ? NSTerminateNow : NSTerminateCancel;
}

- (void)osAppearanceChanged:(NSNotification*)notification {
    // The notification arrives before NSApp.effectiveAppearance updates, so ST bounces through the
    // main queue before reading it back. Same trick here.
    dispatch_async(dispatch_get_main_queue(), ^{
      px_application_handler().appearance_changed();
    });
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)application {
    return YES;
}

@end

// ─────────────────────────────────────────────────────────────────────────────────────────────────
// FLAT API: PROCESS
// ─────────────────────────────────────────────────────────────────────────────────────────────────

namespace {
PXApplicationDelegate* g_app_delegate = nil;
}

void px_init(const char* app_name, const char* bundle_id, int argc, char** argv, uint32_t flags) {
    [PXApplication sharedApplication];
    px_mac_install_before_waiting_observer();

    g_app_delegate = [[PXApplicationDelegate alloc] init];
    NSApp.delegate = g_app_delegate;
    [NSDistributedNotificationCenter.defaultCenter
        addObserver:g_app_delegate
           selector:@selector(osAppearanceChanged:)
               name:@"AppleInterfaceThemeChangedNotification"
             object:nil];

    build_main_menu(app_name);
}

void px_run_event_loop() {
    if (NSApp.activationPolicy == NSApplicationActivationPolicyProhibited) {
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    }
    [NSApp run];
}

void px_exit_event_loop() {
    [NSApp stop:nil];
    // -[NSApplication stop:] only takes effect once the loop processes another event, so post a
    // no-op to wake it immediately.
    NSEvent* wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                       location:NSZeroPoint
                                  modifierFlags:0
                                      timestamp:0
                                   windowNumber:0
                                        context:nil
                                        subtype:0
                                          data1:0
                                          data2:0];
    [NSApp postEvent:wake atStart:YES];
}

void px_set_timeout(base::function<void() &&>&& fn, int milliseconds) {
    __block base::function<void() &&> callback = std::move(fn);
    dispatch_after(
        dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(milliseconds) * NSEC_PER_MSEC),
        dispatch_get_main_queue(), ^{
          std::move(callback)();
        });
}

bool px_os_in_dark_mode() {
    NSAppearanceName name = [NSApp.effectiveAppearance
        bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
    return [name isEqualToString:NSAppearanceNameDarkAqua];
}

double px_caret_blink_time() {
    static const NSInteger period =
        [NSUserDefaults.standardUserDefaults integerForKey:@"NSTextInsertionPointBlinkPeriod"];
    if (period == 0) return 1.0;
    if (period == 1) return 0.0;
    return period / 1000.0;
}

void px_show_error(px_window_t* parent, const char* message) {
    NSAlert* alert = [[NSAlert alloc] init];
    alert.alertStyle = NSAlertStyleCritical;
    alert.messageText = message ? @(message) : @"";
    [alert addButtonWithTitle:@"OK"];

    if (parent && parent->window) {
        [alert beginSheetModalForWindow:parent->window completionHandler:nil];
    } else {
        [alert runModal];
    }
}

void px_open_url(const char* url) {
    if (!url) {
        return;
    }
    NSURL* ns_url = [NSURL URLWithString:@(url)];
    if (ns_url) {
        [NSWorkspace.sharedWorkspace openURL:ns_url];
    }
}

double px_now() { return px_mac_host_time_seconds(mach_absolute_time()); }

double px_mac_host_time_seconds(uint64_t ticks) {
    static const mach_timebase_info_data_t timebase = [] {
        mach_timebase_info_data_t value{};
        mach_timebase_info(&value);
        return value;
    }();
    return static_cast<double>(ticks) * static_cast<double>(timebase.numer) /
           static_cast<double>(timebase.denom) / 1'000'000'000.0;
}
