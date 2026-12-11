// Embedding (ADR-0020 decisions 3, 4): a target can draw into a framebuffer the host owns, and the
// renderer leaves the host's GL state as it found it.
#include "gl_harness.hpp"

#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/render_backend_contract.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <format>

namespace {

using coil::render::captureNow;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::Painter;
using coil::render::targetDesc;
using coil::render_opengl::FramebufferBinding;

// The few GL calls the test makes as the host, typed as the GL specification declares them.
using GlEnum = std::uint32_t;
using GlUint = std::uint32_t;
using GlInt = std::int32_t;
constexpr GlEnum kTexture2d = 0x0DE1;
constexpr GlEnum kRgba = 0x1908;
constexpr GlEnum kRgba8 = 0x8058;
constexpr GlEnum kUnsignedByte = 0x1401;
constexpr GlEnum kFramebuffer = 0x8D40;
constexpr GlEnum kColorAttachment0 = 0x8CE0;
constexpr GlEnum kScissorTest = 0x0C11;
constexpr GlEnum kBlend = 0x0BE2;
constexpr GlEnum kViewport = 0x0BA2;
constexpr GlEnum kDrawFramebufferBinding = 0x8CA6;
constexpr GlEnum kBlendSrcRgb = 0x80C9;
constexpr GlEnum kBlendDstRgb = 0x80C8;
constexpr GlEnum kSrcAlpha = 0x0302;
constexpr GlEnum kOneMinusSrcAlpha = 0x0303;

struct Host {
    using GenFn = void (*)(GlInt, GlUint*);
    using BindFn = void (*)(GlEnum, GlUint);
    using TexImageFn = void (*)(GlEnum, GlInt, GlInt, GlInt, GlInt, GlInt, GlEnum, GlEnum,
                                const void*);
    using AttachFn = void (*)(GlEnum, GlEnum, GlEnum, GlUint, GlInt);
    using CapFn = void (*)(GlEnum);
    using IsEnabledFn = std::uint8_t (*)(GlEnum);
    using GetIntFn = void (*)(GlEnum, GlInt*);
    using ViewportFn = void (*)(GlInt, GlInt, GlInt, GlInt);
    using BlendFn = void (*)(GlEnum, GlEnum, GlEnum, GlEnum);

    GenFn genTextures = gpu_tests::GlHarness::glFunction<GenFn>("glGenTextures");
    BindFn bindTexture = gpu_tests::GlHarness::glFunction<BindFn>("glBindTexture");
    TexImageFn texImage2D = gpu_tests::GlHarness::glFunction<TexImageFn>("glTexImage2D");
    GenFn genFramebuffers = gpu_tests::GlHarness::glFunction<GenFn>("glGenFramebuffers");
    BindFn bindFramebuffer = gpu_tests::GlHarness::glFunction<BindFn>("glBindFramebuffer");
    AttachFn framebufferTexture2D =
        gpu_tests::GlHarness::glFunction<AttachFn>("glFramebufferTexture2D");
    CapFn enable = gpu_tests::GlHarness::glFunction<CapFn>("glEnable");
    IsEnabledFn isEnabled = gpu_tests::GlHarness::glFunction<IsEnabledFn>("glIsEnabled");
    GetIntFn getIntegerv = gpu_tests::GlHarness::glFunction<GetIntFn>("glGetIntegerv");
    ViewportFn viewport = gpu_tests::GlHarness::glFunction<ViewportFn>("glViewport");
    BlendFn blendFuncSeparate = gpu_tests::GlHarness::glFunction<BlendFn>("glBlendFuncSeparate");

    [[nodiscard]] GlInt integer(GlEnum name) const {
        GlInt value = 0;
        getIntegerv(name, &value);
        return value;
    }
};

TEST(OpenGlHost, DrawsIntoTheHostsFramebufferAndRestoresItsState) {
    auto harness = gpu_tests::GlHarness::create();
    ASSERT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
    const Host gl;

    // The host's own 32 x 32 framebuffer, as an engine's viewport or UI pass would have.
    GlUint texture = 0;
    gl.genTextures(1, &texture);
    gl.bindTexture(kTexture2d, texture);
    gl.texImage2D(kTexture2d, 0, static_cast<GlInt>(kRgba8), 32, 32, 0, kRgba, kUnsignedByte,
                  nullptr);
    GlUint hostFramebuffer = 0;
    gl.genFramebuffers(1, &hostFramebuffer);
    gl.bindFramebuffer(kFramebuffer, hostFramebuffer);
    gl.framebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2d, texture, 0);
    gl.bindFramebuffer(kFramebuffer, 0);

    // State a host might have set for its own drawing.
    gl.enable(kScissorTest);
    gl.enable(kBlend);
    gl.viewport(3, 4, 50, 60);
    gl.blendFuncSeparate(kSrcAlpha, kOneMinusSrcAlpha, kSrcAlpha, kOneMinusSrcAlpha);

    auto& renderer = (*harness)->renderer();
    const auto target = renderer.createFramebufferTarget(
        targetDesc(32.0F, 32.0F), FramebufferBinding{.framebuffer = hostFramebuffer});
    ASSERT_TRUE(target.has_value());
    DrawList frame;
    Painter painter{frame};
    painter.fillRect(
        coil::Rect{.origin = {.x = 8.0F, .y = 4.0F}, .size = {.width = 16.0F, .height = 8.0F}},
        Color{.r = 0.0F, .g = 1.0F, .b = 0.0F, .a = 1.0F});
    ASSERT_TRUE(renderer.submit(*target, frame).has_value());
    ASSERT_TRUE(renderer.present(*target).has_value());

    // The host's state is as it was.
    EXPECT_EQ(gl.isEnabled(kScissorTest), 1);
    EXPECT_EQ(gl.isEnabled(kBlend), 1);
    std::array<GlInt, 4> viewport{};
    gl.getIntegerv(kViewport, viewport.data());
    EXPECT_EQ(viewport, (std::array<GlInt, 4>{3, 4, 50, 60}));
    EXPECT_EQ(gl.integer(kBlendSrcRgb), static_cast<GlInt>(kSrcAlpha));
    EXPECT_EQ(gl.integer(kBlendDstRgb), static_cast<GlInt>(kOneMinusSrcAlpha));
    EXPECT_EQ(gl.integer(kDrawFramebufferBinding), 0);

    // The frame is in the host's framebuffer: green inside the rect, transparent outside.
    const auto shown = captureNow(renderer, *target);
    ASSERT_TRUE(shown.has_value());
    EXPECT_EQ(shown->image.pixel(8, 4), (coil::Pixel{.r = 0, .g = 255, .b = 0, .a = 255}));
    EXPECT_EQ(shown->image.pixel(23, 11), (coil::Pixel{.r = 0, .g = 255, .b = 0, .a = 255}));
    EXPECT_EQ(shown->image.pixel(7, 4), (coil::Pixel{}));
    EXPECT_EQ(shown->image.pixel(24, 12), (coil::Pixel{}));
}

} // namespace
