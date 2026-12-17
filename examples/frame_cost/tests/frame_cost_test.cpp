// frame_cost: what large user interfaces may draw. Counts, unlike times, are the same everywhere.
#include "frame_cost.hpp"

#include <coil/core/ui_context.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/testing/recording_render_backend.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace {

/// How many commands each scene draws.
std::vector<std::size_t> commandCounts() {
    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    const auto scenes = frame_cost::makeScenes(context, engine, engine.addFont({}));
    std::vector<std::size_t> counts;
    if (!scenes) {
        return counts;
    }
    const coil::platform::testing::FakeClock clock;
    coil::render::testing::RecordingRenderBackend renderer;
    for (const frame_cost::Scene& scene : *scenes) {
        const auto cost = frame_cost::measure(*scene.root, renderer, clock);
        counts.push_back(cost ? cost->commands : 0);
    }
    return counts;
}

TEST(FrameCost, OnlyWhatIsInViewIsDrawn) {
    const std::vector<std::size_t> counts = commandCounts();
    ASSERT_EQ(counts.size(), 5U);
    EXPECT_GT(*std::ranges::min_element(counts), 100U) << "each has something in view";
    EXPECT_LT(counts.at(1), 1'500U) << "10,000 rows have 160,000 commands";
    EXPECT_LT(counts.at(2), 1'500U) << "and a million rows 100 times as many";
    EXPECT_LT(counts.at(3), 5'000U) << "some of the 2,000 nodes";
    EXPECT_LT(counts.at(4), 30'000U) << "all of them, without details";
}

} // namespace
