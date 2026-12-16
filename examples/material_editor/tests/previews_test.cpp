// Previews on screen: pictures resampled to their exact size, and surfaces only for what is seen
// and changed.
#include "evaluator.hpp"
#include "image_library.hpp"
#include "image_resize.hpp"
#include "material_graph.hpp"
#include "preview_surfaces.hpp"

#include <coil/foundation/image.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/testing/recording_render_backend.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace {

using coil::render::SurfaceId;
using coil::render::testing::RecordingRenderBackend;
using material_editor::Evaluator;
using material_editor::ImageLibrary;
using material_editor::MaterialGraph;
using material_editor::NodeId;
using material_editor::NodeKind;
using material_editor::PreviewSurfaces;
using material_editor::resized;

constexpr coil::Pixel kRed{.r = 255, .g = 0, .b = 0, .a = 255};
constexpr coil::Pixel kBlue{.r = 0, .g = 0, .b = 255, .a = 255};

/// A `width` x 1 picture: red, and blue from column `blueFrom` on.
coil::Image row(std::uint32_t width, std::uint32_t blueFrom) {
    coil::Image image{width, 1};
    std::uint32_t x = 0;
    for (coil::Pixel& pixel : image.pixels()) {
        pixel = x++ < blueFrom ? kRed : kBlue;
    }
    return image;
}

TEST(Resized, TheSameSizeIsTheSamePicture) {
    EXPECT_EQ(resized(row(5, 2), 5, 1), row(5, 2));
}

TEST(Resized, ShrinkingAveragesWhatEachPixelCovers) {
    const coil::Image half = resized(row(8, 4), 1, 1);
    EXPECT_EQ(half.pixel(0, 0), (coil::Pixel{.r = 128, .g = 0, .b = 128, .a = 255}));
}

TEST(Resized, EnlargingIsSmoothAndKeepsTheEdges) {
    const coil::Image wide = resized(row(2, 1), 8, 3);
    EXPECT_EQ(wide.pixel(0, 0), kRed);
    EXPECT_EQ(wide.pixel(7, 2), kBlue);
    const coil::Pixel left = wide.pixel(3, 1).value_or(coil::Pixel{});
    const coil::Pixel right = wide.pixel(4, 1).value_or(coil::Pixel{});
    EXPECT_GT(left.r, left.b);
    EXPECT_GT(left.b, 60) << "a blend, not a step";
    EXPECT_GT(right.b, right.r);
}

TEST(Resized, TransparentPixelsAddNoColour) {
    coil::Image image = row(2, 1);
    image.pixels().back().a = 0;
    const coil::Pixel mixed = resized(image, 1, 1).pixel(0, 0).value_or(coil::Pixel{});
    EXPECT_EQ(mixed, (coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 128}));
    EXPECT_EQ(resized(coil::Image{}, 2, 2), (coil::Image{2, 2}));
    EXPECT_TRUE(resized(image, 0, 5).pixels().empty());
}

/// A red and a green Color node with their previews in a renderer.
struct Bench {
    Bench() {
        paint(red, 1.0F, 0.0F);
        paint(green, 0.0F, 1.0F);
    }

    void paint(NodeId id, float r, float g) {
        EXPECT_TRUE(graph.setParam(id, 0, r) && graph.setParam(id, 1, g) &&
                    graph.setParam(id, 2, 0.0F));
    }

    void update(const std::vector<NodeId>& shown, std::uint32_t side) {
        evaluator.update(graph, library);
        EXPECT_TRUE(surfaces.update(evaluator, shown, side).has_value());
    }

    /// The pixels of node `id`'s surface.
    [[nodiscard]] coil::Image shownFor(NodeId id) const {
        const std::optional<SurfaceId> surface = surfaces.find(id);
        EXPECT_TRUE(surface.has_value());
        return renderer.surfacePixels(surface.value_or(SurfaceId{}))
            .value_or(std::nullopt)
            .value_or(coil::Image{});
    }

    MaterialGraph graph;
    ImageLibrary library;
    Evaluator evaluator{16};
    RecordingRenderBackend renderer;
    PreviewSurfaces surfaces{renderer};
    NodeId red = graph.add(NodeKind::Color, {});
    NodeId green = graph.add(NodeKind::Color, {});
};

constexpr coil::Pixel kGreen{.r = 0, .g = 255, .b = 0, .a = 255};

TEST(PreviewSurfaces, NodesInViewGetOneAtTheAskedSizeThatFollowsChanges) {
    Bench b;
    b.update({b.red}, 20);
    EXPECT_EQ(b.surfaces.find(b.green), std::nullopt) << "not in view yet";
    EXPECT_EQ(b.shownFor(b.red).width(), 20U);
    EXPECT_EQ(b.shownFor(b.red).pixel(19, 19), kRed);
    b.paint(b.red, 0.0F, 1.0F);
    b.update({b.red, b.green}, 20);
    EXPECT_EQ(b.shownFor(b.red).pixel(0, 0), kGreen);
    EXPECT_EQ(b.shownFor(b.green).pixel(0, 0), kGreen);
    b.update({b.red}, 33);
    EXPECT_EQ(b.shownFor(b.red).width(), 33U);
    EXPECT_EQ(b.shownFor(b.red).pixel(32, 0), kGreen);
    EXPECT_EQ(b.shownFor(b.green).width(), 20U) << "out of view: left alone";
}

TEST(PreviewSurfaces, RemovedNodesAndReleaseDestroyTheirSurfaces) {
    Bench b;
    b.update({b.red, b.green}, 8);
    const SurfaceId gone = b.surfaces.find(b.red).value_or(SurfaceId{});
    const SurfaceId kept = b.surfaces.find(b.green).value_or(SurfaceId{});
    EXPECT_TRUE(b.graph.remove(b.red));
    b.update({b.green}, 8);
    EXPECT_EQ(b.surfaces.find(b.red), std::nullopt);
    EXPECT_FALSE(b.renderer.surfacePixels(gone).has_value()) << "destroyed";
    EXPECT_TRUE(b.renderer.surfacePixels(kept).has_value());
    EXPECT_TRUE(b.surfaces.release().has_value());
    EXPECT_FALSE(b.renderer.surfacePixels(kept).has_value());
    EXPECT_TRUE(b.surfaces.release().has_value()) << "nothing left to do";
}

} // namespace
