// Rendering one node's picture at another size, and only what it needs.
#include "evaluator.hpp"
#include "export_image.hpp"
#include "image_library.hpp"
#include "material_graph.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <stop_token>
#include <vector>

namespace {

using coil::foundation::Expected;
using material_editor::Connection;
using material_editor::ImageLibrary;
using material_editor::MaterialGraph;
using material_editor::NodeId;
using material_editor::NodeKind;
using material_editor::renderPicture;

/// Noise goes into both colours of a mix, which goes into a material; a checker feeds nothing.
struct Wall {
    Wall() {
        EXPECT_EQ(graph.connect(noise, mix, 0), Connection::Made);
        EXPECT_EQ(graph.connect(noise, mix, 1), Connection::Made);
        EXPECT_EQ(graph.connect(mix, material, 0), Connection::Made);
    }

    MaterialGraph graph;
    ImageLibrary library;
    NodeId checker = graph.add(NodeKind::Checker, {});
    NodeId material = graph.add(NodeKind::Material, {});
    NodeId mix = graph.add(NodeKind::Mix, {});
    NodeId noise = graph.add(NodeKind::Noise, {});
};

constexpr std::uint32_t kSide = 16;

TEST(RenderPicture, IsWhatThePreviewShows) {
    const Wall wall;
    material_editor::Evaluator evaluator{kSide};
    evaluator.update(wall.graph, wall.library);
    for (const NodeId id : {wall.checker, wall.material, wall.mix, wall.noise}) {
        const Expected<coil::Image> picture =
            renderPicture(wall.graph, wall.library, id, kSide, {}, [](double) {});
        const coil::Image* const preview = evaluator.preview(id);
        ASSERT_TRUE(picture.has_value() && preview != nullptr);
        EXPECT_EQ(*picture, *preview) << id;
    }
}

TEST(RenderPicture, ComputesOnlyWhatTheNodeNeeds) {
    const Wall wall;
    std::vector<double> reports;
    const auto note = [&reports](double part) { reports.push_back(part); };
    EXPECT_TRUE(renderPicture(wall.graph, wall.library, wall.mix, kSide, {}, note).has_value());
    EXPECT_EQ(reports, (std::vector{0.0, 0.5})) << "the noise and the mix";
}

TEST(RenderPicture, StopsWhenAskedAndRefusesUnknownNodes) {
    const Wall wall;
    std::stop_source stop;
    int reports = 0;
    const Expected<coil::Image> stopped =
        renderPicture(wall.graph, wall.library, wall.material, kSide, stop.get_token(),
                      [&stop, &reports](double) {
                          ++reports;
                          stop.request_stop();
                      });
    ASSERT_FALSE(stopped.has_value());
    EXPECT_EQ(stopped.error().code(), coil::foundation::ErrorCode::Cancelled);
    EXPECT_EQ(reports, 1);

    const Expected<coil::Image> unknown =
        renderPicture(wall.graph, wall.library, 99, kSide, {}, [](double) {});
    ASSERT_FALSE(unknown.has_value());
    EXPECT_EQ(unknown.error().code(), coil::foundation::ErrorCode::NotFound);
}

} // namespace
