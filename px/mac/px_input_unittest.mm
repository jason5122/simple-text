#include "px/mac/px_mac_private.h"
#include <gtest/gtest.h>
#include <string>
#include <vector>

@interface PXView : NSView
- (instancetype)initWithPXW:(px_window_t*)window;
@end

@interface PXTestScroll : NSEvent
@property(nonatomic) NSEventPhase testPhase;
@property(nonatomic) NSEventPhase momentum;
@property(nonatomic) BOOL precise;
@end

@implementation PXTestScroll
@synthesize testPhase, momentum, precise;
- (NSPoint)locationInWindow {
    return NSZeroPoint;
}
- (NSEventModifierFlags)modifierFlags {
    return 0;
}
- (NSTimeInterval)timestamp {
    return 1;
}
- (CGFloat)scrollingDeltaX {
    return 1;
}
- (CGFloat)scrollingDeltaY {
    return -2;
}
- (BOOL)hasPreciseScrollingDeltas {
    return self.precise;
}
- (NSEventPhase)phase {
    return self.testPhase;
}
- (NSEventPhase)momentumPhase {
    return self.momentum;
}
@end

@interface PXTestFileDrag : NSObject
@property(nonatomic, strong) NSPasteboard* draggingPasteboard;
@end

@implementation PXTestFileDrag
@synthesize draggingPasteboard;
- (NSPoint)draggingLocation {
    return NSZeroPoint;
}
@end

namespace {

class InputEvents : public dummy_px_window_event_handler {
public:
    px_event_t scroll{};
    std::vector<std::string> files;
    std::vector<bool> multiple;

    bool handle_event(px_event_t* event) override {
        if (event->type == PX_EVENT_SCROLL) scroll = *event;
        if (event->type == PX_EVENT_DROP_FILES) {
            EXPECT_EQ(event->path_count, 1);
            if (event->path_count == 1) files.emplace_back(event->paths[0]);
            multiple.push_back(event->multiple_files);
        }
        return false;
    }
};

TEST(CocoaInputTest, WheelAndTrackpadCarrySignedDeltasAndPhase) {
    InputEvents handler;
    px_window_t window;
    window.handler = &handler;
    PXView* view = [[PXView alloc] initWithPXW:&window];
    PXTestScroll* event = [PXTestScroll new];
    [view scrollWheel:event];
    EXPECT_EQ(handler.scroll.wheel_delta.x, -1);
    EXPECT_EQ(handler.scroll.wheel_delta.y, 2);
    EXPECT_EQ(handler.scroll.scroll_delta.y, -32);
    EXPECT_EQ(handler.scroll.precise_delta.y, 0);
    EXPECT_EQ(handler.scroll.scroll_phase, px_scroll_phase::none);

    event.precise = YES;
    event.testPhase = NSEventPhaseChanged;
    event.momentum = NSEventPhaseBegan;
    [view scrollWheel:event];
    EXPECT_EQ(handler.scroll.wheel_delta.y, 0);
    EXPECT_EQ(handler.scroll.precise_delta.y, 2);
    EXPECT_EQ(handler.scroll.scroll_phase, px_scroll_phase::began);
    event.momentum = NSEventPhaseChanged;
    [view scrollWheel:event];
    EXPECT_EQ(handler.scroll.scroll_phase, px_scroll_phase::changed);
    event.testPhase = NSEventPhaseCancelled;
    [view scrollWheel:event];
    EXPECT_EQ(handler.scroll.precise_delta.y, 0);
    EXPECT_EQ(handler.scroll.scroll_delta.y, 0);
    EXPECT_EQ(handler.scroll.scroll_phase, px_scroll_phase::cancelled);
    event.momentum = NSEventPhaseEnded;
    [view scrollWheel:event];
    EXPECT_EQ(handler.scroll.scroll_phase, px_scroll_phase::ended);
}

TEST(CocoaInputTest, FinderDropDeliversEachFileEvenWhenHandlerReturnsFalse) {
    InputEvents handler;
    px_window_t window;
    window.handler = &handler;
    PXView* view = [[PXView alloc] initWithPXW:&window];
    PXTestFileDrag* drag = [PXTestFileDrag new];
    drag.draggingPasteboard = [NSPasteboard pasteboardWithUniqueName];
    NSArray* urls = @[
        [NSURL fileURLWithPath:@"/tmp/px-drop-first.txt"],
        [NSURL fileURLWithPath:@"/tmp/px-drop-second.txt"]
    ];
    ASSERT_TRUE([drag.draggingPasteboard writeObjects:urls]);
    id<NSDraggingInfo> info = (id)drag;
    EXPECT_EQ([view draggingEntered:info], NSDragOperationGeneric);
    EXPECT_EQ([view draggingUpdated:info], NSDragOperationGeneric);
    EXPECT_TRUE(handler.files.empty());
    EXPECT_TRUE([view performDragOperation:info]);
    [drag.draggingPasteboard releaseGlobally];
    EXPECT_EQ(handler.files,
              (std::vector<std::string>{"/tmp/px-drop-first.txt", "/tmp/px-drop-second.txt"}));
    EXPECT_EQ(handler.multiple, (std::vector<bool>{true, true}));
}

}  // namespace
