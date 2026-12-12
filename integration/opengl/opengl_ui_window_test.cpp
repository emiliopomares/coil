// UiWindow's direct presentation on a real GL window (ADR-0020 decision 5, SPEC-0048 rule 7): the
// frame is drawn by render_opengl into the target the callback made, shown by swapping the window's
// buffers, and matches what render_software draws for the same tree.
#include "gl_harness.hpp"

#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/system_clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/render_backend_contract.hpp>
#include <coil/render_software/software_render_backend.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <memory>
#include <optional>

namespace {

using coil::Expected;
using coil::Image;
using coil::Pixel;
using coil::core::DirectPresentation;
using coil::core::UiContext;
using coil::core::UiWindow;
using coil::render::captureNow;
using coil::render::Color;
using coil::render::CornerRadii;
using coil::render::DrawList;
using coil::render::RenderTargetDesc;
using coil::render::RenderTargetId;

/// Fills its bounds and draws a translucent rounded panel inset in them.
class Panel final : public coil::core::Widget {
public:
    explicit Panel(UiContext& context)
        : Widget(context) {}

protected:
    void paint(coil::render::Painter& painter) const override {
        painter.fillRect(bounds(), Color{.r = 0.12F, .g = 0.12F, .b = 0.14F, .a = 1.0F});
        const coil::Rect inner{
            .origin = {.x = 6.5F, .y = 9.25F},
            .size = {.width = bounds().size.width - 13.0F, .height = bounds().size.height - 20.0F}};
        painter.fillRoundedRect(inner, CornerRadii::all(7.0F),
                                Color{.r = 0.2F, .g = 0.6F, .b = 0.9F, .a = 0.7F});
    }
};

/// Whether every pixel of `gl` is within 1 per channel of `reference`.
::testing::AssertionResult matches(const Image& gl, const Image& reference) {
    if (gl.width() != reference.width() || gl.height() != reference.height()) {
        return ::testing::AssertionFailure()
               << std::format("size {}x{} vs {}x{}", gl.width(), gl.height(), reference.width(),
                              reference.height());
    }
    const auto near = [](std::uint8_t a, std::uint8_t b) { return std::abs(a - b) <= 1; };
    int misses = 0;
    for (std::uint32_t y = 0; y < gl.height(); ++y) {
        for (std::uint32_t x = 0; x < gl.width(); ++x) {
            const Pixel a = gl.pixel(x, y).value_or(Pixel{});
            const Pixel b = reference.pixel(x, y).value_or(Pixel{});
            if (!(near(a.r, b.r) && near(a.g, b.g) && near(a.b, b.b) && near(a.a, b.a))) {
                ++misses;
            }
        }
    }
    if (misses == 0) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << misses << " pixels differ";
}

TEST(OpenGlUiWindow, DirectFrameIsDrawnOnTheGpuAndShownBySwapping) {
    auto harness = gpu_tests::GlHarness::create();
    ASSERT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
    gpu_tests::GlHarness& gl = **harness;

    const coil::platform::SystemClock clock;
    coil::platform::FrameScheduler scheduler{clock, std::chrono::milliseconds{16}};
    UiContext context;
    context.setFrameScheduler(&scheduler);
    std::optional<RenderTargetId> target;
    std::optional<RenderTargetDesc> desc;
    int swaps = 0;
    const DirectPresentation direct{
        .createTarget = [&gl, &target,
                         &desc](const RenderTargetDesc& wanted) -> Expected<RenderTargetId> {
            Expected<RenderTargetId> made = gl.renderer().createTarget(wanted);
            if (made) {
                target = *made;
                desc = wanted;
            }
            return made;
        },
        .frameDone = [&gl, &swaps] -> Expected<void> {
            ++swaps;
            return gl.context->swapBuffers();
        }};
    auto made = UiWindow::create(context, *gl.windows, gl.renderer(), gl.window,
                                 std::make_unique<Panel>(context), direct);
    ASSERT_TRUE(made.has_value()) << std::format("{}", made.error());
    UiWindow& ui = **made;

    const Expected<void> rendered = ui.renderFrame();
    ASSERT_TRUE(rendered.has_value()) << std::format("{}", rendered.error());
    EXPECT_EQ(swaps, 1);
    const RenderTargetId id = target.value_or(RenderTargetId{});
    const RenderTargetDesc used = desc.value_or(RenderTargetDesc{});
    ASSERT_TRUE(target.has_value());
    EXPECT_EQ(used.size, (coil::Size{.width = 64.0F, .height = 64.0F}));

    const auto shown = captureNow(gl.renderer(), id);
    ASSERT_TRUE(shown.has_value()) << std::format("{}", shown.error());
    DrawList frame;
    ui.root().paintTree(frame);
    coil::render_software::SoftwareRenderBackend software;
    const auto reference = software.createTarget(used);
    ASSERT_TRUE(reference.has_value());
    ASSERT_TRUE(software.submit(*reference, frame).has_value());
    ASSERT_TRUE(software.present(*reference).has_value());
    const auto expected = captureNow(software, *reference);
    ASSERT_TRUE(expected.has_value());
    EXPECT_TRUE(matches(shown->image, expected->image));
}

} // namespace
