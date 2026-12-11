// render_opengl passes the RenderBackend contract suite (SPEC-0020, SPEC-0025) on a real context.
#include "gl_harness.hpp"

#include <coil/render/render_backend.hpp>
#include <coil/render/render_backend_contract.hpp>

#include <gtest/gtest.h>

#include <format>
#include <memory>

namespace coil::render {

template <>
struct RenderBackendContractTraits<gpu_tests::GlRenderBackend> {
    static std::unique_ptr<RenderBackend> make() {
        auto harness = gpu_tests::GlHarness::create();
        if (!harness) {
            ADD_FAILURE() << "no GL context: " << std::format("{}", harness.error());
            return nullptr;
        }
        return std::make_unique<gpu_tests::GlRenderBackend>(std::move(*harness));
    }
};

using GlImplementations = ::testing::Types<gpu_tests::GlRenderBackend>;
INSTANTIATE_TYPED_TEST_SUITE_P(OpenGl, RenderBackendContract, GlImplementations);

} // namespace coil::render
