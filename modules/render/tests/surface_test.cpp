// GPU surfaces in the render port (ADR-0009, ADR-0020 slice 5): DrawSurface, the Painter, the
// port's defaults for renderers without surfaces, and the recording double.
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/tasks/async_result.hpp>

#include <gtest/gtest.h>

#include <limits>
#include <optional>
#include <span>

namespace {

using coil::Image;
using coil::Pixel;
using coil::Rect;
using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::render::DrawCommand;
using coil::render::DrawList;
using coil::render::DrawSurface;
using coil::render::Painter;
using coil::render::RenderBackend;
using coil::render::RenderTargetDesc;
using coil::render::RenderTargetId;
using coil::render::SurfaceId;
using coil::render::SurfaceSize;
using coil::render::testing::RecordingRenderBackend;

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// A renderer that implements only the required methods, so it keeps the surface defaults.
class NoSurfaces final : public RenderBackend {
public:
    Expected<RenderTargetId> createTarget(const RenderTargetDesc& /*desc*/) override {
        return RenderTargetId{.value = 1};
    }

    Expected<void> destroyTarget(RenderTargetId /*id*/) override { return {}; }

    Expected<void> resizeTarget(RenderTargetId /*id*/, const RenderTargetDesc& /*desc*/) override {
        return {};
    }

    Expected<void> submit(RenderTargetId /*id*/, const DrawList& /*frame*/) override { return {}; }

    Expected<void> present(RenderTargetId /*id*/) override { return {}; }

    coil::tasks::AsyncResult<coil::render::CapturedFrame>
    capture(RenderTargetId /*id*/, std::optional<Rect> /*region*/) override {
        return coil::tasks::AsyncResult<coil::render::CapturedFrame>::failed(
            coil::Error{ErrorCode::Unavailable, "none"});
    }
};

TEST(Surface, PainterRecordsDrawSurfaceAndSkipsDegenerateRects) {
    DrawList list;
    {
        Painter painter{list};
        painter.drawSurface(rect(1, 2, 30, 20), SurfaceId{.value = 4});
        painter.drawSurface(rect(0, 0, 0, 10), SurfaceId{.value = 4});
        painter.drawSurface(rect(0, 0, -1, 10), SurfaceId{.value = 4});
        painter.drawSurface(rect(std::numeric_limits<float>::quiet_NaN(), 0, 5, 5),
                            SurfaceId{.value = 4});
    }
    const std::span<const DrawCommand> commands = list.commands();
    ASSERT_EQ(commands.size(), 1U);
    const DrawCommand expected =
        DrawSurface{.rect = rect(1, 2, 30, 20), .surface = SurfaceId{.value = 4}};
    EXPECT_EQ(commands.front(), expected);
}

TEST(Surface, RenderersWithoutSurfacesReportUnavailable) {
    NoSurfaces backend;
    EXPECT_EQ(backend.createSurface(SurfaceSize{.width = 1, .height = 1}).error().code(),
              ErrorCode::Unavailable);
    EXPECT_EQ(backend.resizeSurface(SurfaceId{.value = 1}, SurfaceSize{}).error().code(),
              ErrorCode::Unavailable);
    EXPECT_EQ(backend.destroySurface(SurfaceId{.value = 1}).error().code(), ErrorCode::Unavailable);
    EXPECT_EQ(backend.writeSurface(SurfaceId{.value = 1}, Image{1, 1}).error().code(),
              ErrorCode::Unavailable);
}

TEST(Surface, TheRecordingDoubleKeepsSurfaceSizes) {
    RecordingRenderBackend backend;
    const auto first = backend.createSurface(SurfaceSize{.width = 3, .height = 4});
    const auto second = backend.createSurface(SurfaceSize{});
    ASSERT_TRUE(first.has_value() && second.has_value());
    EXPECT_EQ(first->value, 1U);
    EXPECT_EQ(second->value, 2U);
    EXPECT_EQ(backend.surfaceSize(*first), (SurfaceSize{.width = 3, .height = 4}));
    ASSERT_TRUE(backend.resizeSurface(*first, SurfaceSize{.width = 8, .height = 1}).has_value());
    EXPECT_EQ(backend.surfaceSize(*first), (SurfaceSize{.width = 8, .height = 1}));
    ASSERT_TRUE(backend.destroySurface(*first).has_value());
    EXPECT_EQ(backend.surfaceSize(*first).error().code(), ErrorCode::NotFound);
    EXPECT_EQ(backend.destroySurface(*first).error().code(), ErrorCode::NotFound);
    EXPECT_EQ(backend.resizeSurface(*first, SurfaceSize{}).error().code(), ErrorCode::NotFound);
    EXPECT_TRUE(SurfaceSize{}.isEmpty());
    EXPECT_TRUE((SurfaceSize{.width = 2, .height = 0}).isEmpty());
    EXPECT_FALSE((SurfaceSize{.width = 2, .height = 1}).isEmpty());
}

TEST(Surface, TheRecordingDoubleChecksAndKeepsWrittenPixels) {
    RecordingRenderBackend backend;
    const auto id = backend.createSurface(SurfaceSize{.width = 2, .height = 1});
    ASSERT_TRUE(id.has_value());
    EXPECT_EQ(backend.surfacePixels(*id).value_or(Image{1, 1}), std::nullopt);
    Image image{2, 1};
    image.pixels().back() = Pixel{.r = 9, .g = 8, .b = 7, .a = 255};
    ASSERT_TRUE(backend.writeSurface(*id, image).has_value());
    EXPECT_EQ(backend.surfacePixels(*id).value_or(std::nullopt), std::optional<Image>{image});
    EXPECT_EQ(backend.writeSurface(*id, Image{1, 2}).error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(backend.writeSurface(SurfaceId{.value = 99}, image).error().code(),
              ErrorCode::NotFound);
    ASSERT_TRUE(backend.resizeSurface(*id, SurfaceSize{.width = 2, .height = 1}).has_value());
    EXPECT_EQ(backend.surfacePixels(*id).value_or(Image{1, 1}), std::nullopt); // a resize clears
    ASSERT_TRUE(backend.destroySurface(*id).has_value());
    EXPECT_EQ(backend.surfacePixels(*id).error().code(), ErrorCode::NotFound);
}

} // namespace
