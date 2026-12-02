// The CAOpenGLLayer backing.
//
// All windows share the CGL context and its glyph atlases. Each layer owns a
// persistent framebuffer. A paint updates its dirty rectangles and blits the
// visible area into Core Animation's drawable before calling super.

#include "px/gl_render_context.h"
#include "px/mac/px_mac_private.h"
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <algorithm>
#include <vector>

// CAOpenGLLayer and CGL are deprecated as of macOS 10.14; build 4212 uses them, and
// mirroring that is the point of this experiment.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

// The renderer caches programs, vertex arrays and glyph textures for this context.
CGLContextObj px_mac_gl_context() {
    static CGLContextObj context = nullptr;
    if (context) return context;

    // CGL has no 3.3 profile selector. Keep its 4.1 core context while the shared renderer uses
    // only the OpenGL 3.3 feature set and GLSL 3.30.
    const CGLPixelFormatAttribute attributes[] = {
        kCGLPFAColorSize,     static_cast<CGLPixelFormatAttribute>(24),
        kCGLPFAAlphaSize,     static_cast<CGLPixelFormatAttribute>(8),
        kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_GL4_Core),
        kCGLPFANoRecovery,    kCGLPFAAllowOfflineRenderers,
        kCGLPFABackingStore,  static_cast<CGLPixelFormatAttribute>(0),
    };

    CGLPixelFormatObj format = nullptr;
    GLint npix = 0;
    if (CGLChoosePixelFormat(attributes, &format, &npix) != kCGLNoError || !format) {
        NSLog(@"px: CGLChoosePixelFormat failed");
        return nullptr;
    }
    const CGLError error = CGLCreateContext(format, nullptr, &context);
    CGLReleasePixelFormat(format);
    if (error != kCGLNoError) return nullptr;
    const GLint swap_interval = 0;
    CGLSetParameter(context, kCGLCPSwapInterval, &swap_interval);
    return context;
}

// ─────────────────────────────────────────────────────────────────────────────────────────────────

@interface PXOpenGLLayer : CAOpenGLLayer {
    __weak PXWindow* _window;
    GLuint _framebuffer;
    GLuint _colorRenderbuffer;
    GLuint _stencilRenderbuffer;
    GLsizei _backingWidth;
    GLsizei _backingHeight;
}
- (instancetype)initWithPXW:(px_window_t*)pxw;
@end

@implementation PXOpenGLLayer

- (instancetype)initWithPXW:(px_window_t*)pxw {
    self = [super init];
    if (self) {
        _window = pxw->window;
    }
    return self;
}

- (void)dealloc {
    if (_framebuffer || _colorRenderbuffer || _stencilRenderbuffer) {
        CGLContextObj context = px_mac_gl_context();
        CGLContextObj previous = CGLGetCurrentContext();
        CGLLockContext(context);
        CGLSetCurrentContext(context);
        if (_stencilRenderbuffer) glDeleteRenderbuffers(1, &_stencilRenderbuffer);
        if (_colorRenderbuffer) glDeleteRenderbuffers(1, &_colorRenderbuffer);
        if (_framebuffer) glDeleteFramebuffers(1, &_framebuffer);
        CGLSetCurrentContext(previous);
        CGLUnlockContext(context);
    }
}

- (CGLPixelFormatObj)copyCGLPixelFormatForDisplayMask:(uint32_t)mask {
    return CGLGetPixelFormat(px_mac_gl_context());
}

- (void)releaseCGLPixelFormat:(CGLPixelFormatObj)pf {
    // Intentionally empty: the pixel format is a shared global. `ret`, same as ST.
}

- (CGLContextObj)copyCGLContextForPixelFormat:(CGLPixelFormatObj)pf {
    return px_mac_gl_context();
}

- (void)releaseCGLContext:(CGLContextObj)ctx {
    // Intentionally empty: the context is a shared global.
}

- (void)drawInCGLContext:(CGLContextObj)ctx
             pixelFormat:(CGLPixelFormatObj)pf
            forLayerTime:(CFTimeInterval)t
             displayTime:(const CVTimeStamp*)ts {
    PXWindow* native = _window;
    px_window_t* window = native.pxWindow;
    if (!window) {
        return;
    }

    window->has_painted = true;
    window->handler->pre_paint();
    dispatch_post_event_callbacks();
    if (!native.pxWindow) return;

    const double scale = px_window_dpi_scale_factor(window);

    const vec2 size = px_window_size(window);
    const vec2 device{size.x * scale, size.y * scale};
    const GLsizei width = static_cast<GLsizei>(device.x);
    const GLsizei height = static_cast<GLsizei>(device.y);
    if (width < 1 || height < 1) {
        return;
    }

    std::vector<rect> dirty;
    dirty.swap(window->dirty);
    window->invalidated_count = 0;

    GLint destinationDrawFramebuffer = 0;
    GLint previousReadFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &destinationDrawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousReadFramebuffer);

    if (!_framebuffer) {
        glGenFramebuffers(1, &_framebuffer);
        glGenRenderbuffers(1, &_colorRenderbuffer);
        glGenRenderbuffers(1, &_stencilRenderbuffer);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, _framebuffer);
    if (_backingWidth < width || _backingHeight < height) {
        _backingWidth = std::max(_backingWidth, width + 30);
        _backingHeight = std::max(_backingHeight, height + 30);

        glBindRenderbuffer(GL_RENDERBUFFER, _colorRenderbuffer);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, _backingWidth, _backingHeight);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER,
                                  _colorRenderbuffer);

        glBindRenderbuffer(GL_RENDERBUFFER, _stencilRenderbuffer);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_STENCIL_INDEX8, _backingWidth,
                              _backingHeight);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                                  _stencilRenderbuffer);

        // Storage was replaced, so every visible pixel must be reconstructed this frame.
        dirty.clear();
        dirty.push_back(rect{0.0, 0.0, size.x, size.y});
    }

    const bool framebufferComplete =
        glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (!framebufferComplete) {
        NSLog(@"px: persistent framebuffer is incomplete; drawing directly to CA drawable");
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(destinationDrawFramebuffer));
        // A CA drawable is not our persistent backing store. Reconstruct it completely, and use
        // only the coarse scissor path: the drawable has no stencil.
        dirty.clear();
        dirty.push_back(rect{0.0, 0.0, size.x, size.y});
    }

    glViewport(0, 0, width, height);
    const rect windowBounds{0.0, 0.0, size.x, size.y};
    const rect paint_bounds = px_normalize_dirty_rects(dirty, windowBounds);
    {
        gl_render_context rc(device, scale, paint_bounds, dirty.data(),
                             static_cast<int>(dirty.size()), framebufferComplete);
        window->handler->paint(&rc, paint_bounds, dirty.data(), static_cast<int>(dirty.size()));
        rc.finish();
    }

    if (framebufferComplete) {
        glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(destinationDrawFramebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, _framebuffer);
        glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT,
                          GL_NEAREST);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousReadFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(destinationDrawFramebuffer));

    // Flushes and swaps.
    [super drawInCGLContext:ctx pixelFormat:pf forLayerTime:t displayTime:ts];
}

@end

// ─────────────────────────────────────────────────────────────────────────────────────────────────

CALayer* px_mac_make_gl_layer(px_window_t* window) {
    if (!px_mac_gl_context()) return nil;
    PXOpenGLLayer* layer = [[PXOpenGLLayer alloc] initWithPXW:window];

    // Not asynchronous: redraws come from setNeedsDisplayInRect: and the display link.
    layer.asynchronous = NO;
    layer.needsDisplayOnBoundsChange = YES;
    layer.opaque = window->window.opaque;
    layer.contentsScale = px_window_dpi_scale_factor(window);

    return layer;
}

#pragma clang diagnostic pop
