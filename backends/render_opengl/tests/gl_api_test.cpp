// The GL function table loads every entry point through the injected lookup (ADR-0020 decision 2).
#include <coil/foundation/error.hpp>
#include <coil/render_opengl/gl_api.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <string_view>

namespace {

using coil::foundation::ErrorCode;
using coil::render_opengl::GlProc;
using coil::render_opengl::gl::loadGlFunctions;

void fakeEntryPoint() {}

TEST(GlApi, FillsTheTableFromTheLookup) {
    const auto result =
        loadGlFunctions([](const char* /*name*/) -> GlProc { return &fakeEntryPoint; });
    ASSERT_TRUE(result.has_value());
    EXPECT_NE(result->clear, nullptr);
    EXPECT_NE(result->drawArraysInstanced, nullptr);
    EXPECT_NE(result->checkFramebufferStatus, nullptr);
}

TEST(GlApi, AsksForEveryEntryPointOnce) {
    std::set<std::string> asked;
    const auto result = loadGlFunctions([&asked](const char* name) -> GlProc {
        asked.insert(name);
        return &fakeEntryPoint;
    });
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(asked.contains("glClear"));
    EXPECT_TRUE(asked.contains("glVertexAttribDivisor"));
    EXPECT_EQ(asked.size(), 55U); // every entry of GlFunctions, each asked once
}

TEST(GlApi, AMissingEntryPointIsUnavailableAndNamed) {
    const auto result = loadGlFunctions([](const char* name) -> GlProc {
        return std::string_view{name} == "glReadPixels" ? nullptr : &fakeEntryPoint;
    });
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code(), ErrorCode::Unavailable);
    EXPECT_NE(result.error().message().find("glReadPixels"), std::string::npos);
}

} // namespace
