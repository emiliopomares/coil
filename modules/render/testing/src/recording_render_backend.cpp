#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/tasks/async_result.hpp>

#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <vector>

namespace coil::render::testing {

namespace {

/// Size finite and >= 0, scale finite and > 0 (SPEC-0020 rule 1).
bool isValid(const RenderTargetDesc& desc) {
    return std::isfinite(desc.size.width) && std::isfinite(desc.size.height) &&
           desc.size.width >= 0.0F && desc.size.height >= 0.0F && std::isfinite(desc.scale) &&
           desc.scale > 0.0F;
}

std::unexpected<Error> invalidDesc() {
    return makeUnexpected(ErrorCode::InvalidArgument,
                          "a render target needs a finite size >= 0 and a finite scale > 0");
}

std::unexpected<Error> unknownTarget(RenderTargetId id) {
    return makeUnexpected(ErrorCode::NotFound, std::format("render target {}", id.value));
}

} // namespace

Expected<RenderTargetId> RecordingRenderBackend::createTarget(const RenderTargetDesc& desc) {
    if (!isValid(desc)) {
        return invalidDesc();
    }
    const RenderTargetId id{.value = m_nextId++};
    m_targets.emplace(id.value, Target{.desc = desc, .frames = {}, .presents = 0});
    return id;
}

Expected<void> RecordingRenderBackend::destroyTarget(RenderTargetId id) {
    if (m_targets.erase(id.value) == 0) {
        return unknownTarget(id);
    }
    return {};
}

Expected<void> RecordingRenderBackend::resizeTarget(RenderTargetId id,
                                                    const RenderTargetDesc& desc) {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    if (!isValid(desc)) {
        return invalidDesc();
    }
    target->second.desc = desc;
    return {};
}

Expected<void> RecordingRenderBackend::submit(RenderTargetId id, const DrawList& frame) {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    target->second.frames.push_back(frame);
    return {};
}

Expected<void> RecordingRenderBackend::present(RenderTargetId id) {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    ++target->second.presents;
    return {};
}

tasks::AsyncResult<CapturedFrame> RecordingRenderBackend::capture(RenderTargetId id,
                                                                  std::optional<Rect> region) {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return tasks::AsyncResult<CapturedFrame>::failed(unknownTarget(id).error());
    }
    const Expected<PixelRect> pixels = captureRect(target->second.desc, region);
    if (!pixels) {
        return tasks::AsyncResult<CapturedFrame>::failed(pixels.error());
    }
    return tasks::AsyncResult<CapturedFrame>::ready(CapturedFrame{
        .image = Image{pixels->width, pixels->height}, .scale = target->second.desc.scale});
}

Expected<std::vector<DrawList>> RecordingRenderBackend::frames(RenderTargetId id) const {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    return target->second.frames;
}

Expected<std::size_t> RecordingRenderBackend::presentCount(RenderTargetId id) const {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    return target->second.presents;
}

Expected<RenderTargetDesc> RecordingRenderBackend::desc(RenderTargetId id) const {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    return target->second.desc;
}

namespace {

std::unexpected<Error> unknownSurface(SurfaceId id) {
    return makeUnexpected(ErrorCode::NotFound, std::format("surface {}", id.value));
}

} // namespace

Expected<SurfaceId> RecordingRenderBackend::createSurface(SurfaceSize size) {
    const SurfaceId id{.value = m_nextSurface++};
    m_surfaces.emplace(id.value, size);
    return id;
}

Expected<void> RecordingRenderBackend::resizeSurface(SurfaceId id, SurfaceSize size) {
    const auto surface = m_surfaces.find(id.value);
    if (surface == m_surfaces.end()) {
        return unknownSurface(id);
    }
    surface->second = size;
    m_surfacePixels.erase(id.value); // a resize clears the pixels
    return {};
}

Expected<void> RecordingRenderBackend::destroySurface(SurfaceId id) {
    if (m_surfaces.erase(id.value) == 0) {
        return unknownSurface(id);
    }
    m_surfacePixels.erase(id.value);
    return {};
}

Expected<void> RecordingRenderBackend::writeSurface(SurfaceId id, const Image& image) {
    const auto surface = m_surfaces.find(id.value);
    if (surface == m_surfaces.end()) {
        return unknownSurface(id);
    }
    if (image.width() != surface->second.width || image.height() != surface->second.height) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("surface {} is {}x{}, the image {}x{}", id.value,
                                          surface->second.width, surface->second.height,
                                          image.width(), image.height()));
    }
    m_surfacePixels.insert_or_assign(id.value, image);
    return {};
}

Expected<std::optional<Image>> RecordingRenderBackend::surfacePixels(SurfaceId id) const {
    if (!m_surfaces.contains(id.value)) {
        return unknownSurface(id);
    }
    const auto pixels = m_surfacePixels.find(id.value);
    return pixels == m_surfacePixels.end() ? std::nullopt : std::optional<Image>{pixels->second};
}

Expected<SurfaceSize> RecordingRenderBackend::surfaceSize(SurfaceId id) const {
    const auto surface = m_surfaces.find(id.value);
    if (surface == m_surfaces.end()) {
        return unknownSurface(id);
    }
    return surface->second;
}

} // namespace coil::render::testing
