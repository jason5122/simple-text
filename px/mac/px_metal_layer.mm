#include "px/mac/px_mac_private.h"
#include "px/metal_render_context.h"
#include <Metal/Metal.h>
#include <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

@interface PXMetalLayer : CAMetalLayer {
    __weak PXWindow* _window;
    id<MTLCommandQueue> _queue;
    id<MTLTexture> _color;
    id<MTLTexture> _stencil;
    NSUInteger _presentedWidth;
    NSUInteger _presentedHeight;
}
- (instancetype)initWithPXW:(px_window_t*)pxw device:(id<MTLDevice>)device;
@end

@implementation PXMetalLayer

- (instancetype)initWithPXW:(px_window_t*)pxw device:(id<MTLDevice>)device {
    self = [super init];
    if (self) {
        _window = pxw->window;
        _queue = metal_render_command_queue();
        self.device = device;
        self.pixelFormat = MTLPixelFormatBGRA8Unorm;
        self.maximumDrawableCount = 3;
        // The drawable is only ever a blit destination, which framebufferOnly forbids.
        self.framebufferOnly = NO;
        self.presentsWithTransaction = NO;
    }
    return self;
}

- (void)display {
    PXWindow* native = _window;
    px_window_t* window = native.pxWindow;
    if (!window || !_queue) {
        return;
    }

    window->has_painted = true;
    window->handler->pre_paint();
    dispatch_post_event_callbacks();
    if (!native.pxWindow) return;

    double scale = px_window_dpi_scale_factor(window);

    // With no colorspace set, the window server colour-matches CAMetalLayer content from sRGB to
    // the display, which on a P3 panel shifts every chromatic pixel (colour emoji, syntax
    // colours). CAOpenGLLayer content and the CG software path are both treated as already in the
    // display's space, so tag the drawable with the window's colour space to make the match the
    // identity and keep the three backends pixel-identical. Re-checked every frame because the
    // window's space follows the screen it is on.
    CGColorSpaceRef windowColorSpace = window->window.colorSpace.CGColorSpace;
    if (windowColorSpace && (!self.colorspace || !CFEqual(self.colorspace, windowColorSpace))) {
        self.colorspace = windowColorSpace;
    }

    vec2 size = px_window_size(window);
    vec2 device{std::floor(size.x * scale), std::floor(size.y * scale)};
    NSUInteger width = static_cast<NSUInteger>(device.x);
    NSUInteger height = static_cast<NSUInteger>(device.y);
    if (width < 1 || height < 1) {
        return;
    }
    self.drawableSize = CGSizeMake(device.x, device.y);
    rect windowBounds{0.0, 0.0, size.x, size.y};

    if (!_color || width > _color.width || height > _color.height) {
        const NSUInteger backingWidth = std::max(width + 30, _color.width);
        const NSUInteger backingHeight = std::max(height + 30, _color.height);
        MTLTextureDescriptor* descriptor =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                               width:backingWidth
                                                              height:backingHeight
                                                           mipmapped:NO];
        descriptor.usage = MTLTextureUsageRenderTarget;
        descriptor.storageMode = MTLStorageModePrivate;
        id<MTLTexture> color = [self.device newTextureWithDescriptor:descriptor];
        if (!color) return;
        _color = color;
        _color.label = @"px backing color";
        descriptor.pixelFormat = MTLPixelFormatStencil8;
        _stencil = [self.device newTextureWithDescriptor:descriptor];
        _stencil.label = @"px backing stencil";
        window->dirty.assign(1, windowBounds);
        window->invalidated_count = 0;
    }

    id<MTLCommandBuffer> commandBuffer = [_queue commandBuffer];
    auto frame = metal_frame_begin(commandBuffer, _color, _stencil, device);
    if (!frame) {
        [self setNeedsDisplay];
        return;
    }
    commandBuffer.label = @"px frame";

    std::vector<rect> dirty;
    dirty.swap(window->dirty);
    window->invalidated_count = 0;
    const rect paint_bounds = px_normalize_dirty_rects(dirty, windowBounds, _stencil != nil);
    const uint64_t frameId = ++window->next_frame_id;
    {
        metal_render_context rc(frame.get(), scale, paint_bounds, dirty.data(),
                                static_cast<int>(dirty.size()));
        window->current_frame_id = frameId;
        window->handler->paint(&rc, paint_bounds, dirty.data(), static_cast<int>(dirty.size()));
    }
    if (!native.pxWindow) return;
    window->current_frame_id = 0;

    // Acquire only after recording the persistent scene so a temporary drawable shortage never
    // delays painting.
    bool resized = width != _presentedWidth || height != _presentedHeight;
    id<CAMetalDrawable> drawable = [self nextDrawable];
    __block auto presentedCallback = window->frame_presented_callback;
    id<MTLBlitCommandEncoder> blit = drawable ? [commandBuffer blitCommandEncoder] : nil;
    if (!blit) drawable = nil;
    if (drawable) {
        id<MTLTexture> destination = drawable.texture;
        blit.label = @"px present";
        [blit copyFromTexture:_color
                  sourceSlice:0
                  sourceLevel:0
                 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(std::min(width, destination.width),
                                          std::min(height, destination.height), 1)
                    toTexture:destination
             destinationSlice:0
             destinationLevel:0
            destinationOrigin:MTLOriginMake(0, 0, 0)];
        [blit endEncoding];
    }
    if (drawable && presentedCallback) {
        [drawable addPresentedHandler:^(id<MTLDrawable> presentedDrawable) {
          double presentedTime = presentedDrawable.presentedTime;
          dispatch_async(dispatch_get_main_queue(), ^{
            presentedCallback(frameId, presentedTime);
          });
        }];
    }

    // When in fullscreen, Metal presents in direct mode. However, we can't seem to get fully
    // smooth rendering in direct mode, so we force composited mode by setting `opaque = NO`.
    bool fullScreen = (window->window.styleMask & NSWindowStyleMaskFullScreen) != 0;
    BOOL wantOpaque = fullScreen ? NO : native.opaque;
    if (self.opaque != wantOpaque) {
        self.opaque = wantOpaque;
    }

    if (drawable) {
        self.presentsWithTransaction = resized ? YES : NO;
    }
    if (drawable && !resized) {
        [commandBuffer presentDrawable:drawable];
    }
    [commandBuffer commit];
    if (drawable && resized) {
        // presentsWithTransaction requires the buffer to be scheduled before the drawable is
        // presented; only then does the presentation join the current transaction.
        [commandBuffer waitUntilScheduled];
        [drawable present];
    }
    if (drawable) {
        _presentedWidth = width;
        _presentedHeight = height;
    } else {
        // The pool was exhausted. The persistent texture is up to date, so another display will
        // put it on screen.
        [self setNeedsDisplay];
        if (presentedCallback) {
            presentedCallback(frameId, 0.0);
        }
    }
}

@end

// ─────────────────────────────────────────────────────────────────────────────────────────────────

CALayer* px_mac_make_metal_layer(px_window_t* window) {
    id<MTLDevice> device = metal_render_device();
    if (!device || !metal_render_command_queue()) {
        NSLog(@"px: no Metal device is available; using OpenGL");
        return nil;
    }

    PXMetalLayer* layer = [[PXMetalLayer alloc] initWithPXW:window device:device];
    layer.needsDisplayOnBoundsChange = YES;
    layer.opaque = window->window.opaque;
    layer.contentsScale = px_window_dpi_scale_factor(window);
    return layer;
}
