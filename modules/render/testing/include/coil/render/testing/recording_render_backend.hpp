#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/tasks/async_result.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace coil::render::testing {

/// Test double for RenderBackend (ADR-0003): keeps everything it is given, draws nothing.
class RecordingRenderBackend final : public RenderBackend {
public:
    RecordingRenderBackend() = default;
    ~RecordingRenderBackend() override = default;
    RecordingRenderBackend(const RecordingRenderBackend&) = delete;
    RecordingRenderBackend& operator=(const RecordingRenderBackend&) = delete;
    RecordingRenderBackend(RecordingRenderBackend&&) = delete;
    RecordingRenderBackend& operator=(RecordingRenderBackend&&) = delete;

    [[nodiscard]] Expected<RenderTargetId> createTarget(const RenderTargetDesc& desc) override;
    [[nodiscard]] Expected<void> destroyTarget(RenderTargetId id) override;
    [[nodiscard]] Expected<void> resizeTarget(RenderTargetId id,
                                              const RenderTargetDesc& desc) override;
    [[nodiscard]] Expected<void> submit(RenderTargetId id, const DrawList& frame) override;
    [[nodiscard]] Expected<void> present(RenderTargetId id) override;
    /// A transparent image of the captured size: this backend draws nothing (SPEC-0025 rule 6).
    [[nodiscard]] tasks::AsyncResult<CapturedFrame> capture(RenderTargetId id,
                                                            std::optional<Rect> region) override;

    /// Copies of the frames submitted to `id`, oldest first. NotFound for an unknown or destroyed
    /// id.
    [[nodiscard]] Expected<std::vector<DrawList>> frames(RenderTargetId id) const;
    /// Number of present() calls for `id`. NotFound as above.
    [[nodiscard]] Expected<std::size_t> presentCount(RenderTargetId id) const;
    /// The target's current description. NotFound as above.
    [[nodiscard]] Expected<RenderTargetDesc> desc(RenderTargetId id) const;

    /// Surfaces are only recorded: ids from 1, never reused; submit() does not check them.
    [[nodiscard]] Expected<SurfaceId> createSurface(SurfaceSize size) override;
    [[nodiscard]] Expected<void> resizeSurface(SurfaceId id, SurfaceSize size) override;
    [[nodiscard]] Expected<void> destroySurface(SurfaceId id) override;
    /// Checks the id and the size like a real renderer, and keeps the image (surfacePixels()).
    [[nodiscard]] Expected<void> writeSurface(SurfaceId id, const Image& image) override;
    /// The image last written to a live surface, if any. NotFound for an unknown id.
    [[nodiscard]] Expected<std::optional<Image>> surfacePixels(SurfaceId id) const;
    /// A surface's current size. NotFound for an unknown or destroyed id.
    [[nodiscard]] Expected<SurfaceSize> surfaceSize(SurfaceId id) const;

private:
    struct Target {
        RenderTargetDesc desc;
        std::vector<DrawList> frames;
        std::size_t presents = 0;
    };

    std::map<std::uint64_t, Target> m_targets;
    std::uint64_t m_nextId = 1; ///< Ids start at 1 and are never reused.
    std::map<std::uint64_t, SurfaceSize> m_surfaces;
    std::map<std::uint64_t, Image> m_surfacePixels;
    std::uint64_t m_nextSurface = 1;
};

} // namespace coil::render::testing
