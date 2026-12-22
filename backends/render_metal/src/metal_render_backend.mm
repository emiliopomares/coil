#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include "glyph_atlas.hpp"
#include "shaders.hpp"
#include "shape_batch.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render_metal/metal_render_backend.hpp>
#include <coil/tasks/async_result.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace coil::render_metal {

namespace {

using render::RenderTargetDesc;
using render::RenderTargetId;

constexpr std::uint32_t kAtlasSize = 2048;
constexpr MTLPixelFormat kTargetPixelFormat = MTLPixelFormatBGRA8Unorm;
constexpr NSUInteger kInlineBytesLimit = 4096;

struct FrameUniforms {
    float targetWidth = 0.0F;
    float targetHeight = 0.0F;
    float scale = 1.0F;
    float pad = 0.0F;
};

static_assert(sizeof(FrameUniforms) == 16, "FrameUniforms must match MSL layout");

std::unexpected<Error> unknownTarget(RenderTargetId id) {
    return makeUnexpected(ErrorCode::NotFound,
                          std::format("no render target with id {}", id.value));
}

std::unexpected<Error> unknownSurface(render::SurfaceId id) {
    return makeUnexpected(ErrorCode::NotFound, std::format("surface {}", id.value));
}

std::unexpected<Error> invalidDesc() {
    return makeUnexpected(ErrorCode::InvalidArgument,
                          "render target size must be finite and >= 0, and scale finite and > 0");
}

bool isValid(const RenderTargetDesc& desc) {
    return std::isfinite(desc.size.width) && std::isfinite(desc.size.height) &&
           desc.size.width >= 0.0F && desc.size.height >= 0.0F && std::isfinite(desc.scale) &&
           desc.scale > 0.0F;
}

struct PixelSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    [[nodiscard]] bool isEmpty() const noexcept { return width == 0 || height == 0; }
};

PixelSize pixelSizeOf(const RenderTargetDesc& desc) {
    return PixelSize{.width = static_cast<std::uint32_t>(std::ceil(desc.size.width * desc.scale)),
                     .height =
                         static_cast<std::uint32_t>(std::ceil(desc.size.height * desc.scale))};
}

/// Premultiplied 8-bit BGRA to straight 8-bit RGBA `Pixel`.
Pixel bgraPremulToStraight(std::uint8_t b, std::uint8_t g, std::uint8_t r, std::uint8_t a) {
    if (a == 0U) {
        return Pixel{};
    }
    if (a == 255U) {
        return Pixel{.r = r, .g = g, .b = b, .a = 255U};
    }
    const float alpha = static_cast<float>(a) / 255.0F;
    const auto unpremul = [alpha](std::uint8_t channel) {
        const float value = (static_cast<float>(channel) / 255.0F) / alpha;
        return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
    };
    return Pixel{.r = unpremul(r), .g = unpremul(g), .b = unpremul(b), .a = a};
}

std::string nsErrorMessage(NSError* error) {
    if (error == nil) {
        return "unknown Metal error";
    }
    const char* utf8 = [[error localizedDescription] UTF8String];
    return utf8 != nullptr ? std::string{utf8} : std::string{"unknown Metal error"};
}

void clearTextureShared(id<MTLTexture> texture, std::uint32_t width, std::uint32_t height,
                        std::uint32_t bytesPerPixel) {
    if (texture == nil || width == 0 || height == 0) {
        return;
    }
    const std::size_t rowBytes = static_cast<std::size_t>(width) * bytesPerPixel;
    std::vector<std::uint8_t> zeros(rowBytes * height, 0U);
    [texture replaceRegion:MTLRegionMake2D(0, 0, width, height)
               mipmapLevel:0
                 withBytes:zeros.data()
               bytesPerRow:static_cast<NSUInteger>(rowBytes)];
}

struct SurfaceEntry {
    id<MTLTexture> texture = nil;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct Target {
    RenderTargetDesc desc;
    PixelSize size;
    bool owned = true;

    // Offscreen target (owned == true): double-buffered BGRA8Unorm shared textures.
    std::array<id<MTLTexture>, 2> textures{nil, nil};
    std::size_t back = 0;
    id<MTLCommandBuffer> lastCommandBuffer = nil;

    // Layer target (owned == false): caller-owned CAMetalLayer.
    CAMetalLayer* layer = nil;
    id<CAMetalDrawable> pendingDrawable = nil;
    id<MTLCommandBuffer> pendingCommandBuffer = nil;

    [[nodiscard]] id<MTLTexture> shownTexture() const {
        return owned ? textures.at(1 - back) : nil;
    }
};

} // namespace

struct MetalRenderBackend::Impl {
    explicit Impl(const render::FontRasterizer* glyphRasterizer)
        : glyphs{glyphRasterizer} {}

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    ~Impl() {
        @autoreleasepool {
            targets.clear();
            gpuSurfaces.clear();
            shapePipeline = nil;
            meshPipeline = nil;
            atlasTexture = nil;
            dummyPaintTexture = nil;
            dummySurfaceTexture = nil;
            commandQueue = nil;
            device = nil;
        }
    }

    Expected<void> initialize() {
        @autoreleasepool {
            device = MTLCreateSystemDefaultDevice();
            if (device == nil) {
                return makeUnexpected(ErrorCode::Unavailable, "no Metal device available");
            }
            commandQueue = [device newCommandQueue];
            if (commandQueue == nil) {
                return makeUnexpected(ErrorCode::Internal, "failed to create MTLCommandQueue");
            }

            MTLCompileOptions* compileOpts = [[MTLCompileOptions alloc] init];
            compileOpts.languageVersion = MTLLanguageVersion2_4;

            NSString* source =
                [[NSString alloc] initWithBytes:detail::kMetalShadersSource.data()
                                         length:detail::kMetalShadersSource.size()
                                       encoding:NSUTF8StringEncoding];
            NSError* error = nil;
            id<MTLLibrary> library = [device newLibraryWithSource:source
                                                          options:compileOpts
                                                            error:&error];
            if (library == nil) {
                return makeUnexpected(ErrorCode::Internal,
                                      std::format("MSL shader compilation failed: {}",
                                                  nsErrorMessage(error)));
            }

            id<MTLFunction> shapeVert = [library newFunctionWithName:@"shapeVertex"];
            id<MTLFunction> shapeFrag = [library newFunctionWithName:@"shapeFragment"];
            id<MTLFunction> meshVert = [library newFunctionWithName:@"meshVertex"];
            id<MTLFunction> meshFrag = [library newFunctionWithName:@"meshFragment"];
            if (shapeVert == nil || shapeFrag == nil || meshVert == nil || meshFrag == nil) {
                return makeUnexpected(ErrorCode::Internal,
                                      "missing required MSL entry points in compiled library");
            }

            const auto makePipeline = [this](id<MTLFunction> vert, id<MTLFunction> frag,
                                             NSString* label) -> Expected<id<MTLRenderPipelineState>> {
                MTLRenderPipelineDescriptor* desc = [[MTLRenderPipelineDescriptor alloc] init];
                desc.label = label;
                desc.vertexFunction = vert;
                desc.fragmentFunction = frag;
                MTLRenderPipelineColorAttachmentDescriptor* color = desc.colorAttachments[0];
                color.pixelFormat = kTargetPixelFormat;
                color.blendingEnabled = YES;
                // Premultiplied source-over: dst = src * 1 + dst * (1 - src.a)
                color.rgbBlendOperation = MTLBlendOperationAdd;
                color.alphaBlendOperation = MTLBlendOperationAdd;
                color.sourceRGBBlendFactor = MTLBlendFactorOne;
                color.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
                color.sourceAlphaBlendFactor = MTLBlendFactorOne;
                color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;

                NSError* psoError = nil;
                id<MTLRenderPipelineState> pso = [device newRenderPipelineStateWithDescriptor:desc
                                                                                        error:&psoError];
                if (pso == nil) {
                    return makeUnexpected(ErrorCode::Internal,
                                          std::format("failed to create Metal pipeline: {}",
                                                      nsErrorMessage(psoError)));
                }
                return pso;
            };

            if (Expected<id<MTLRenderPipelineState>> pso =
                    makePipeline(shapeVert, shapeFrag, @"CoilShapePipeline");
                !pso) {
                return std::unexpected{pso.error()};
            } else {
                shapePipeline = *pso;
            }

            if (Expected<id<MTLRenderPipelineState>> pso =
                    makePipeline(meshVert, meshFrag, @"CoilMeshPipeline");
                !pso) {
                return std::unexpected{pso.error()};
            } else {
                meshPipeline = *pso;
            }

            if (Expected<void> ready = allocateAtlasTexture(); !ready) {
                return ready;
            }

            // 1x1 dummy textures so every shader texture binding is always valid.
            {
                MTLTextureDescriptor* desc =
                    [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
                                                                       width:1
                                                                      height:1
                                                                   mipmapped:NO];
                desc.storageMode = MTLStorageModeShared;
                desc.usage = MTLTextureUsageShaderRead;
                dummyPaintTexture = [device newTextureWithDescriptor:desc];
                if (dummyPaintTexture == nil) {
                    return makeUnexpected(ErrorCode::Internal,
                                          "failed to allocate dummy paint texture");
                }
                constexpr std::array<float, 4> kZero{0.0F, 0.0F, 0.0F, 0.0F};
                [dummyPaintTexture replaceRegion:MTLRegionMake2D(0, 0, 1, 1)
                                     mipmapLevel:0
                                       withBytes:kZero.data()
                                     bytesPerRow:sizeof(kZero)];
            }
            {
                MTLTextureDescriptor* desc =
                    [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                       width:1
                                                                      height:1
                                                                   mipmapped:NO];
                desc.storageMode = MTLStorageModeShared;
                desc.usage = MTLTextureUsageShaderRead;
                dummySurfaceTexture = [device newTextureWithDescriptor:desc];
                if (dummySurfaceTexture == nil) {
                    return makeUnexpected(ErrorCode::Internal,
                                          "failed to allocate dummy surface texture");
                }
                constexpr std::array<std::uint8_t, 4> kZero{0U, 0U, 0U, 0U};
                [dummySurfaceTexture replaceRegion:MTLRegionMake2D(0, 0, 1, 1)
                                       mipmapLevel:0
                                         withBytes:kZero.data()
                                       bytesPerRow:sizeof(kZero)];
            }

            return {};
        }
    }

    Expected<void> allocateAtlasTexture() {
        MTLTextureDescriptor* desc =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm
                                                               width:atlas.size()
                                                              height:atlas.size()
                                                           mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead;
        atlasTexture = [device newTextureWithDescriptor:desc];
        if (atlasTexture == nil) {
            return makeUnexpected(ErrorCode::Internal, "failed to allocate Metal glyph atlas");
        }
        return {};
    }

    Expected<void> allocateOffscreenTextures(Target& target) const {
        if (target.size.isEmpty()) {
            return {};
        }
        for (__strong id<MTLTexture>& tex : target.textures) {
            MTLTextureDescriptor* desc =
                [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:kTargetPixelFormat
                                                                   width:target.size.width
                                                                  height:target.size.height
                                                               mipmapped:NO];
            desc.storageMode = MTLStorageModeShared;
            desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            tex = [device newTextureWithDescriptor:desc];
            if (tex == nil) {
                target.textures = {nil, nil};
                return makeUnexpected(ErrorCode::Internal,
                                      "failed to allocate offscreen Metal target texture");
            }
            clearTextureShared(tex, target.size.width, target.size.height, 4U);
        }
        return {};
    }

    Expected<void> allocateSurfaceTexture(SurfaceEntry& entry) const {
        if (entry.width == 0 || entry.height == 0) {
            entry.texture = nil;
            return {};
        }
        MTLTextureDescriptor* desc =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                               width:entry.width
                                                              height:entry.height
                                                           mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        entry.texture = [device newTextureWithDescriptor:desc];
        if (entry.texture == nil) {
            return makeUnexpected(ErrorCode::Internal, "failed to allocate Metal surface texture");
        }
        clearTextureShared(entry.texture, entry.width, entry.height, 4U);
        return {};
    }

    struct BuiltSurfaces {
        detail::SurfaceTextures map;
        std::vector<id<MTLTexture>> list;
    };

    [[nodiscard]] BuiltSurfaces collectSurfaces() const {
        BuiltSurfaces result;
        result.list.reserve(gpuSurfaces.size());
        for (const auto& [id, entry] : gpuSurfaces) {
            const auto slot = static_cast<std::uint32_t>(result.list.size());
            result.list.push_back(entry.texture);
            result.map.emplace(
                id, detail::SurfaceTexture{.slot = slot,
                                           .size = render::SurfaceSize{.width = entry.width,
                                                                       .height = entry.height}});
        }
        return result;
    }

    [[nodiscard]] Expected<detail::ShapeFrame> build(const Target& target,
                                                     const render::DrawList& frame,
                                                     const detail::SurfaceTextures& surfaces) {
        const detail::GlyphSource source{.rasterizer = glyphs, .atlas = &atlas};
        for (int attempt = 0; attempt < 2; ++attempt) {
            Expected<std::optional<detail::ShapeFrame>> built = detail::buildFrame(
                frame, target.desc.scale, target.size.width, target.size.height, source, surfaces);
            if (!built) {
                return std::unexpected{built.error()};
            }
            if (built->has_value()) {
                return std::move(**built);
            }
            atlas.clear();
            if (Expected<void> reallocated = allocateAtlasTexture(); !reallocated) {
                return std::unexpected{reallocated.error()};
            }
        }
        return makeUnexpected(ErrorCode::Unavailable,
                              "the frame's glyphs do not fit in the glyph atlas");
    }

    void uploadGlyphs() {
        for (const detail::AtlasUpload& upload : atlas.takeUploads()) {
            [atlasTexture replaceRegion:MTLRegionMake2D(upload.x, upload.y, upload.width,
                                                        upload.height)
                            mipmapLevel:0
                              withBytes:upload.coverage.data()
                            bytesPerRow:static_cast<NSUInteger>(upload.width)];
        }
    }

    [[nodiscard]] id<MTLTexture> makePaintTexture(const detail::ShapeFrame& frame) const {
        if (frame.paintRows == 0 || frame.paintWidth == 0) {
            return dummyPaintTexture;
        }
        MTLTextureDescriptor* desc =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
                                                               width:frame.paintWidth
                                                              height:frame.paintRows
                                                           mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
        if (tex == nil) {
            return dummyPaintTexture;
        }
        const NSUInteger rowBytes =
            static_cast<NSUInteger>(frame.paintWidth) * 4U * sizeof(float);
        [tex replaceRegion:MTLRegionMake2D(0, 0, frame.paintWidth, frame.paintRows)
               mipmapLevel:0
                 withBytes:frame.paints.data()
               bytesPerRow:rowBytes];
        return tex;
    }

    [[nodiscard]] Expected<void> draw(Target& target, const render::DrawList& frame) {
        @autoreleasepool {
            if (target.size.isEmpty()) {
                return {};
            }

            const BuiltSurfaces surfaces = collectSurfaces();
            Expected<detail::ShapeFrame> built = build(target, frame, surfaces.map);
            if (!built) {
                return std::unexpected{built.error()};
            }
            uploadGlyphs();

            id<CAMetalDrawable> drawable = nil;
            id<MTLTexture> renderTexture = nil;
            if (!target.owned) {
                const CGSize desired = CGSizeMake(static_cast<CGFloat>(target.size.width),
                                                  static_cast<CGFloat>(target.size.height));
                if (target.layer.drawableSize.width != desired.width ||
                    target.layer.drawableSize.height != desired.height) {
                    target.layer.drawableSize = desired;
                }
                drawable = [target.layer nextDrawable];
                if (drawable == nil) {
                    // Window minimized/occluded or drawable pool momentarily exhausted: skip frame.
                    return {};
                }
                renderTexture = drawable.texture;
            } else {
                renderTexture = target.textures.at(target.back);
            }

            if (renderTexture == nil) {
                return makeUnexpected(ErrorCode::Internal, "render target texture is null");
            }

            id<MTLCommandBuffer> cmdBuf = [commandQueue commandBuffer];
            if (cmdBuf == nil) {
                return makeUnexpected(ErrorCode::Internal, "failed to create MTLCommandBuffer");
            }

            MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = renderTexture;
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;

            id<MTLRenderCommandEncoder> enc = [cmdBuf renderCommandEncoderWithDescriptor:pass];
            if (enc == nil) {
                return makeUnexpected(ErrorCode::Internal,
                                      "failed to create MTLRenderCommandEncoder");
            }

            const std::vector<detail::ShapeInstance>& shapes = built->instances;
            if (!shapes.empty()) {
                const FrameUniforms uniforms{.targetWidth = static_cast<float>(target.size.width),
                                             .targetHeight = static_cast<float>(target.size.height),
                                             .scale = target.desc.scale,
                                             .pad = 0.0F};
                id<MTLTexture> paintTex = makePaintTexture(*built);

                const NSUInteger shapesBytes =
                    static_cast<NSUInteger>(shapes.size() * sizeof(detail::ShapeInstance));
                id<MTLBuffer> instanceBuf = nil;
                if (shapesBytes > kInlineBytesLimit) {
                    instanceBuf = [device newBufferWithBytes:shapes.data()
                                                      length:shapesBytes
                                                     options:MTLResourceStorageModeShared];
                }

                id<MTLBuffer> meshBuf = nil;
                const NSUInteger meshBytes =
                    static_cast<NSUInteger>(built->corners.size() * sizeof(detail::MeshCorner));
                if (!built->corners.empty() && meshBytes > kInlineBytesLimit) {
                    meshBuf = [device newBufferWithBytes:built->corners.data()
                                                  length:meshBytes
                                                 options:MTLResourceStorageModeShared];
                }

                const auto bindShapeState = [&]() {
                    [enc setRenderPipelineState:shapePipeline];
                    if (instanceBuf != nil) {
                        [enc setVertexBuffer:instanceBuf offset:0 atIndex:0];
                    } else {
                        [enc setVertexBytes:shapes.data() length:shapesBytes atIndex:0];
                    }
                    [enc setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
                    [enc setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
                    [enc setFragmentTexture:atlasTexture atIndex:0];
                    [enc setFragmentTexture:paintTex atIndex:1];
                    [enc setFragmentTexture:dummySurfaceTexture atIndex:2];
                };

                const auto bindMeshState = [&]() {
                    [enc setRenderPipelineState:meshPipeline];
                    if (meshBuf != nil) {
                        [enc setVertexBuffer:meshBuf offset:0 atIndex:0];
                    } else {
                        [enc setVertexBytes:built->corners.data() length:meshBytes atIndex:0];
                    }
                    [enc setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
                    [enc setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
                    [enc setFragmentTexture:paintTex atIndex:1];
                };

                bindShapeState();

                const auto kindOf = [&shapes](std::size_t index) {
                    return shapes.at(index).params.at(0);
                };
                constexpr auto kSurface = static_cast<float>(detail::ShapeKind::Surface);
                constexpr auto kMesh = static_cast<float>(detail::ShapeKind::Mesh);

                std::size_t first = 0;
                while (first < shapes.size()) {
                    if (kindOf(first) == kMesh) {
                        const auto firstCorner =
                            static_cast<NSUInteger>(shapes.at(first).params.at(1));
                        NSUInteger cornerCount = 0;
                        std::size_t end = first;
                        for (; end < shapes.size() && kindOf(end) == kMesh; ++end) {
                            cornerCount += static_cast<NSUInteger>(shapes.at(end).params.at(2));
                        }
                        if (cornerCount > 0) {
                            bindMeshState();
                            [enc drawPrimitives:MTLPrimitiveTypeTriangle
                                    vertexStart:firstCorner
                                    vertexCount:cornerCount];
                            bindShapeState();
                        }
                        first = end;
                        continue;
                    }

                    const bool isSurface = kindOf(first) == kSurface;
                    std::size_t end = first + 1;
                    if (!isSurface) {
                        while (end < shapes.size() && kindOf(end) != kSurface &&
                               kindOf(end) != kMesh) {
                            ++end;
                        }
                        [enc setFragmentTexture:dummySurfaceTexture atIndex:2];
                    } else {
                        const auto slot = static_cast<std::size_t>(shapes.at(first).params.at(1));
                        id<MTLTexture> surfTex =
                            (slot < surfaces.list.size() && surfaces.list.at(slot) != nil)
                                ? surfaces.list.at(slot)
                                : dummySurfaceTexture;
                        [enc setFragmentTexture:surfTex atIndex:2];
                    }

                    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip
                            vertexStart:0
                            vertexCount:4
                          instanceCount:static_cast<NSUInteger>(end - first)
                           baseInstance:static_cast<NSUInteger>(first)];
                    first = end;
                }
            }

            [enc endEncoding];

            if (!target.owned) {
                // Defer presentDrawable + commit until present(id).
                target.pendingDrawable = drawable;
                target.pendingCommandBuffer = cmdBuf;
            } else {
                [cmdBuf commit];
                target.lastCommandBuffer = cmdBuf;
            }
            return {};
        }
    }

    [[nodiscard]] Image readBack(Target& target, render::PixelRect rect) const {
        @autoreleasepool {
            Image image{rect.width, rect.height};
            if (rect.width == 0 || rect.height == 0 || target.size.isEmpty()) {
                return image;
            }

            id<MTLTexture> sourceTex = nil;
            if (target.owned) {
                if (target.lastCommandBuffer != nil) {
                    [target.lastCommandBuffer waitUntilCompleted];
                    target.lastCommandBuffer = nil;
                }
                sourceTex = target.shownTexture();
            } else if (target.pendingDrawable != nil) {
                sourceTex = target.pendingDrawable.texture;
            }

            if (sourceTex == nil) {
                return image;
            }

            const std::size_t pixelCount = static_cast<std::size_t>(rect.width) * rect.height;
            std::vector<std::uint8_t> bgra(pixelCount * 4U, 0U);
            [sourceTex getBytes:bgra.data()
                    bytesPerRow:static_cast<NSUInteger>(rect.width) * 4U
                     fromRegion:MTLRegionMake2D(rect.x, rect.y, rect.width, rect.height)
                    mipmapLevel:0];

            auto out = image.pixels().begin();
            for (std::size_t i = 0; i < pixelCount; ++i) {
                const std::size_t base = i * 4U;
                *out++ = bgraPremulToStraight(bgra.at(base + 0U), bgra.at(base + 1U),
                                              bgra.at(base + 2U), bgra.at(base + 3U));
            }
            return image;
        }
    }

    id<MTLDevice> device = nil;
    id<MTLCommandQueue> commandQueue = nil;
    id<MTLRenderPipelineState> shapePipeline = nil;
    id<MTLRenderPipelineState> meshPipeline = nil;
    const render::FontRasterizer* glyphs = nullptr;
    detail::GlyphAtlas atlas{kAtlasSize};
    id<MTLTexture> atlasTexture = nil;
    id<MTLTexture> dummyPaintTexture = nil;
    id<MTLTexture> dummySurfaceTexture = nil;
    std::unordered_map<std::uint64_t, Target> targets;
    std::uint64_t nextId = 1;
    std::unordered_map<std::uint64_t, SurfaceEntry> gpuSurfaces;
    std::uint64_t nextSurface = 1;
};

Expected<std::unique_ptr<MetalRenderBackend>>
MetalRenderBackend::create(const render::FontRasterizer* glyphs) {
    auto impl = std::make_unique<Impl>(glyphs);
    if (Expected<void> ready = impl->initialize(); !ready) {
        return std::unexpected{ready.error()};
    }
    return std::make_unique<MetalRenderBackend>(std::move(impl));
}

MetalRenderBackend::MetalRenderBackend(std::unique_ptr<Impl> impl) noexcept
    : m_impl{std::move(impl)} {}

MetalRenderBackend::~MetalRenderBackend() = default;

void* MetalRenderBackend::device() const noexcept {
    return (__bridge void*)m_impl->device;
}

void* MetalRenderBackend::commandQueue() const noexcept {
    return (__bridge void*)m_impl->commandQueue;
}

Expected<RenderTargetId> MetalRenderBackend::createLayerTarget(const RenderTargetDesc& desc,
                                                               MetalLayerBinding binding) {
    if (!isValid(desc)) {
        return invalidDesc();
    }
    if (binding.metalLayer == nullptr) {
        return makeUnexpected(ErrorCode::InvalidArgument, "metalLayer must not be null");
    }
    @autoreleasepool {
        CAMetalLayer* layer = (__bridge CAMetalLayer*)binding.metalLayer;
        layer.device = m_impl->device;
        layer.pixelFormat = kTargetPixelFormat;
        layer.framebufferOnly = NO;

        const PixelSize pixelSize = pixelSizeOf(desc);
        if (!pixelSize.isEmpty()) {
            layer.drawableSize = CGSizeMake(static_cast<CGFloat>(pixelSize.width),
                                            static_cast<CGFloat>(pixelSize.height));
        }

        Target target;
        target.desc = desc;
        target.size = pixelSize;
        target.owned = false;
        target.layer = layer;

        const RenderTargetId id{.value = m_impl->nextId++};
        m_impl->targets.emplace(id.value, std::move(target));
        return id;
    }
}

Expected<RenderTargetId> MetalRenderBackend::createTarget(const RenderTargetDesc& desc) {
    if (!isValid(desc)) {
        return invalidDesc();
    }
    @autoreleasepool {
        Target target;
        target.desc = desc;
        target.size = pixelSizeOf(desc);
        target.owned = true;
        if (Expected<void> allocated = m_impl->allocateOffscreenTextures(target); !allocated) {
            return std::unexpected{allocated.error()};
        }
        const RenderTargetId id{.value = m_impl->nextId++};
        m_impl->targets.emplace(id.value, std::move(target));
        return id;
    }
}

Expected<void> MetalRenderBackend::destroyTarget(RenderTargetId id) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    @autoreleasepool {
        m_impl->targets.erase(found);
    }
    return {};
}

Expected<void> MetalRenderBackend::resizeTarget(RenderTargetId id, const RenderTargetDesc& desc) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    if (!isValid(desc)) {
        return invalidDesc();
    }
    @autoreleasepool {
        Target& target = found->second;
        target.desc = desc;
        target.size = pixelSizeOf(desc);
        if (!target.owned) {
            target.pendingDrawable = nil;
            target.pendingCommandBuffer = nil;
            if (!target.size.isEmpty()) {
                target.layer.drawableSize = CGSizeMake(static_cast<CGFloat>(target.size.width),
                                                       static_cast<CGFloat>(target.size.height));
            }
            return {};
        }
        target.lastCommandBuffer = nil;
        target.textures = {nil, nil};
        target.back = 0;
        return m_impl->allocateOffscreenTextures(target);
    }
}

Expected<void> MetalRenderBackend::submit(RenderTargetId id, const render::DrawList& frame) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    if (m_impl->glyphs == nullptr) {
        const bool hasText =
            std::ranges::any_of(frame.commands(), [](const render::DrawCommand& command) {
                return std::holds_alternative<render::DrawGlyphRun>(command);
            });
        if (hasText) {
            return makeUnexpected(ErrorCode::Unavailable,
                                  "this renderer has no FontRasterizer for glyph runs");
        }
    }
    return m_impl->draw(found->second, frame);
}

Expected<void> MetalRenderBackend::present(RenderTargetId id) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    @autoreleasepool {
        Target& target = found->second;
        if (target.owned) {
            target.back = 1 - target.back;
        } else if (target.pendingCommandBuffer != nil && target.pendingDrawable != nil) {
            [target.pendingCommandBuffer presentDrawable:target.pendingDrawable];
            [target.pendingCommandBuffer commit];
            target.pendingCommandBuffer = nil;
            target.pendingDrawable = nil;
        }
    }
    return {};
}

tasks::AsyncResult<render::CapturedFrame> MetalRenderBackend::capture(RenderTargetId id,
                                                                      std::optional<Rect> region) {
    using Result = tasks::AsyncResult<render::CapturedFrame>;
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return Result::failed(unknownTarget(id).error());
    }
    const Expected<render::PixelRect> pixels = render::captureRect(found->second.desc, region);
    if (!pixels) {
        return Result::failed(pixels.error());
    }
    Image image = m_impl->readBack(found->second, *pixels);
    return Result::ready(
        render::CapturedFrame{.image = std::move(image), .scale = found->second.desc.scale});
}

Expected<render::SurfaceId> MetalRenderBackend::createSurface(render::SurfaceSize size) {
    @autoreleasepool {
        SurfaceEntry entry{.texture = nil, .width = size.width, .height = size.height};
        if (Expected<void> allocated = m_impl->allocateSurfaceTexture(entry); !allocated) {
            return std::unexpected{allocated.error()};
        }
        const render::SurfaceId id{.value = m_impl->nextSurface++};
        m_impl->gpuSurfaces.emplace(id.value, std::move(entry));
        return id;
    }
}

Expected<void> MetalRenderBackend::resizeSurface(render::SurfaceId id, render::SurfaceSize size) {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    @autoreleasepool {
        SurfaceEntry& entry = found->second;
        entry.texture = nil;
        entry.width = size.width;
        entry.height = size.height;
        if (Expected<void> allocated = m_impl->allocateSurfaceTexture(entry); !allocated) {
            entry = SurfaceEntry{};
            return allocated;
        }
    }
    return {};
}

Expected<void> MetalRenderBackend::destroySurface(render::SurfaceId id) {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    @autoreleasepool {
        m_impl->gpuSurfaces.erase(found);
    }
    return {};
}

Expected<void> MetalRenderBackend::writeSurface(render::SurfaceId id, const Image& image) {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    const SurfaceEntry& entry = found->second;
    if (image.width() != entry.width || image.height() != entry.height) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("surface {} is {}x{}, the image {}x{}", id.value,
                                          entry.width, entry.height, image.width(),
                                          image.height()));
    }
    if (entry.texture == nil) {
        return {};
    }
    @autoreleasepool {
        // Row 0 at top -> Metal top-left origin, straight RGBA8, no Y-flip needed.
        [entry.texture replaceRegion:MTLRegionMake2D(0, 0, entry.width, entry.height)
                         mipmapLevel:0
                           withBytes:image.pixels().data()
                         bytesPerRow:static_cast<NSUInteger>(entry.width) * 4U];
    }
    return {};
}

Expected<MetalSurface> MetalRenderBackend::metalSurface(render::SurfaceId id) const {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    const SurfaceEntry& entry = found->second;
    if (entry.texture == nil) {
        return MetalSurface{};
    }
    return MetalSurface{.texture = (__bridge void*)entry.texture,
                        .width = entry.width,
                        .height = entry.height};
}

} // namespace coil::render_metal
