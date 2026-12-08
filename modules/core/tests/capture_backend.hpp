#pragma once
// SPEC-0048: a RenderBackend test fake for UiWindow tests (also used by SPEC-0049 and SPEC-0050).

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/tasks/async_result.hpp>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace coil::core::testing {

/// Opaque red, what CaptureBackend's captures contain.
inline constexpr foundation::Pixel kCaptureRed{.r = 255, .g = 0, .b = 0, .a = 255};

/// Delegates to a RecordingRenderBackend, records the ids of the targets it creates, and returns
/// from capture() an opaque red image of the captured pixel size, or, after
/// setCapturesPending(true), a result that never completes (its promise is kept alive).
class CaptureBackend final : public render::RenderBackend {
public:
    CaptureBackend() = default;
    ~CaptureBackend() override = default;
    CaptureBackend(const CaptureBackend&) = delete;
    CaptureBackend& operator=(const CaptureBackend&) = delete;
    CaptureBackend(CaptureBackend&&) = delete;
    CaptureBackend& operator=(CaptureBackend&&) = delete;

    [[nodiscard]] Expected<render::RenderTargetId>
    createTarget(const render::RenderTargetDesc& desc) override {
        Expected<render::RenderTargetId> id = m_recording.createTarget(desc);
        if (id) {
            m_created.push_back(*id);
        }
        return id;
    }

    [[nodiscard]] Expected<void> destroyTarget(render::RenderTargetId id) override {
        return m_recording.destroyTarget(id);
    }

    [[nodiscard]] Expected<void> resizeTarget(render::RenderTargetId id,
                                              const render::RenderTargetDesc& desc) override {
        return m_recording.resizeTarget(id, desc);
    }

    [[nodiscard]] Expected<void> submit(render::RenderTargetId id,
                                        const render::DrawList& frame) override {
        return m_recording.submit(id, frame);
    }

    [[nodiscard]] Expected<void> present(render::RenderTargetId id) override {
        return m_recording.present(id);
    }

    [[nodiscard]] tasks::AsyncResult<render::CapturedFrame>
    capture(render::RenderTargetId id, std::optional<foundation::Rect> region) override {
        if (m_pending) {
            tasks::AsyncPair<render::CapturedFrame> pair =
                tasks::makeAsync<render::CapturedFrame>();
            m_promises.push_back(std::move(pair.promise));
            return std::move(pair.result);
        }
        tasks::AsyncResult<render::CapturedFrame> recorded = m_recording.capture(id, region);
        std::optional<Expected<render::CapturedFrame>> outcome = recorded.take();
        if (!outcome.has_value()) {
            return tasks::AsyncResult<render::CapturedFrame>::failed(
                Error{ErrorCode::Internal, "recording capture not ready"});
        }
        if (!outcome->has_value()) {
            return tasks::AsyncResult<render::CapturedFrame>::failed(outcome->error());
        }
        render::CapturedFrame frame = std::move(**outcome);
        std::ranges::fill(frame.image.pixels(), kCaptureRed);
        return tasks::AsyncResult<render::CapturedFrame>::ready(std::move(frame));
    }

    /// Whether later captures stay pending.
    void setCapturesPending(bool pending) { m_pending = pending; }

    /// The ids of every target created, in order.
    [[nodiscard]] const std::vector<render::RenderTargetId>& created() const { return m_created; }

    /// The recording backend, to inspect frames, presents and target descriptions.
    [[nodiscard]] const render::testing::RecordingRenderBackend& recording() const {
        return m_recording;
    }

private:
    render::testing::RecordingRenderBackend m_recording;
    std::vector<render::RenderTargetId> m_created;
    std::vector<tasks::AsyncPromise<render::CapturedFrame>> m_promises;
    bool m_pending = false;
};

} // namespace coil::core::testing
