#include "px/mac/px_offscreen_mac.h"

#include "px/metal_render_context.h"
#import <Metal/Metal.h>
#include <cmath>
#include <memory>
#include <utility>

namespace {

class metal_offscreen final : public px_offscreen_t {
public:
    bool create(double width, double height, double dpi_scale);
    bool paint(px_window_event_handler* handler) override;
    int width() const override { return width_; }
    int height() const override { return height_; }
    const uint32_t* pixels() const override {
        return static_cast<const uint32_t*>(completed_.contents);
    }

private:
    rect bounds_;
    double dpi_scale_ = 1.0;
    int width_ = 0;
    int height_ = 0;
    id<MTLCommandQueue> queue_;
    id<MTLTexture> color_;
    id<MTLTexture> stencil_;
    id<MTLBuffer> readback_;
    id<MTLBuffer> completed_;
};

bool metal_offscreen::create(double width, double height, double dpi_scale) {
    id<MTLDevice> device = metal_render_device();
    queue_ = metal_render_command_queue();
    if (!device || !queue_) return false;
    bounds_ = {0, 0, width, height};
    dpi_scale_ = dpi_scale;
    width_ = static_cast<int>(std::lround(width * dpi_scale));
    height_ = static_cast<int>(std::lround(height * dpi_scale));
    if (width_ <= 0 || height_ <= 0) return false;

    MTLTextureDescriptor* descriptor =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                           width:width_
                                                          height:height_
                                                       mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModePrivate;
    color_ = [device newTextureWithDescriptor:descriptor];
    if (!color_) return false;
    color_.label = @"px offscreen color";
    descriptor.pixelFormat = MTLPixelFormatStencil8;
    stencil_ = [device newTextureWithDescriptor:descriptor];
    stencil_.label = @"px offscreen stencil";

    return true;
}

bool metal_offscreen::paint(px_window_event_handler* handler) {
    id<MTLCommandBuffer> command_buffer = [queue_ commandBuffer];
    if (!command_buffer) {
        return false;
    }
    command_buffer.label = @"px offscreen frame";

    handler->pre_paint();

    {
        std::unique_ptr<metal_frame> frame = metal_frame_begin(
            command_buffer, color_, stencil_,
            {static_cast<double>(width_), static_cast<double>(height_)}, completed_ == nil);
        if (!frame) {
            return false;
        }
        metal_render_context rc(frame.get(), dpi_scale_, bounds_, &bounds_, 1);
        handler->paint(&rc, bounds_, &bounds_, 1);
    }

    const size_t row_bytes = static_cast<size_t>(width_) * sizeof(uint32_t);
    const size_t byte_count = row_bytes * static_cast<size_t>(height_);
    if (!readback_) {
        readback_ = [queue_.device newBufferWithLength:byte_count
                                               options:MTLResourceStorageModeShared];
        if (!readback_) return false;
        readback_.label = @"px offscreen readback";
    }

    id<MTLBlitCommandEncoder> blit = [command_buffer blitCommandEncoder];
    if (!blit) return false;
    blit.label = @"px offscreen readback";
    [blit copyFromTexture:color_
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(0, 0, 0)
                      sourceSize:MTLSizeMake(static_cast<NSUInteger>(width_),
                                             static_cast<NSUInteger>(height_), 1)
                        toBuffer:readback_
               destinationOffset:0
          destinationBytesPerRow:row_bytes
        destinationBytesPerImage:byte_count];
    [blit endEncoding];

    [command_buffer commit];
    [command_buffer waitUntilCompleted];
    if (command_buffer.status != MTLCommandBufferStatusCompleted) {
        return false;
    }

    // Readers keep the last successful image if a later blit fails.
    std::swap(completed_, readback_);
    return true;
}
}  // namespace

std::unique_ptr<px_offscreen_t> px_create_metal_offscreen(double width,
                                                          double height,
                                                          double dpi_scale) {
    auto surface = std::make_unique<metal_offscreen>();
    return surface->create(width, height, dpi_scale) ? std::move(surface) : nullptr;
}
