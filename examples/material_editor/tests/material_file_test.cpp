// Material files: what is written reads back the same, pictures move with their folder, and text
// that is no material is refused.
#include "image_library.hpp"
#include "material_file.hpp"
#include "material_graph.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace {

using coil::foundation::Expected;
using material_editor::Connection;
using material_editor::ImageId;
using material_editor::ImageLibrary;
using material_editor::MaterialGraph;
using material_editor::NodeId;
using material_editor::NodeKind;

/// Reads `text` from /work, with no pictures.
Expected<MaterialGraph> read(std::string_view text) {
    return material_editor::readMaterial(text, "/work",
                                         [](const std::string&) -> ImageId { return 0; });
}

TEST(MaterialFile, EveryKindOfNodeReadsBackAsItWas) {
    MaterialGraph graph;
    float position = 0.1F;
    for (const NodeKind kind : material_editor::kNodeKinds) {
        const NodeId id = graph.add(kind, {.x = position, .y = -position});
        position *= 1.7F;
        if (!material_editor::nodeSpec(kind).params.empty()) {
            graph.setParam(id, 0, 0.123456F);
        }
    }
    const Expected<std::string> text = material_editor::writeMaterial(graph, {}, "/work");
    ASSERT_TRUE(text.has_value());
    const Expected<MaterialGraph> back = read(*text);
    ASSERT_TRUE(back.has_value()) << *text;
    EXPECT_EQ(*back, graph);
}

TEST(MaterialFile, KeepsTheWiresAndTheDrawingOrder) {
    MaterialGraph graph;
    const NodeId gone = graph.add(NodeKind::Color, {});
    const NodeId color = graph.add(NodeKind::Color, {});
    const NodeId mix = graph.add(NodeKind::Mix, {});
    ASSERT_EQ(graph.connect(color, mix, 1), Connection::Made);
    graph.remove(gone);
    graph.raise(color); // Now drawn after the node it feeds.
    const Expected<MaterialGraph> back =
        read(material_editor::writeMaterial(graph, {}, "").value_or(""));
    ASSERT_TRUE(back.has_value());
    ASSERT_EQ(back->nodes().size(), 2U);
    EXPECT_EQ(back->nodes().front().kind, NodeKind::Mix);
    EXPECT_TRUE(back->linkInto(back->nodes().front().id, 1).has_value());
    EXPECT_EQ(back->links().size(), 1U);
}

TEST(MaterialFile, PicturesInItsFolderMoveWithIt) {
    ImageLibrary library;
    MaterialGraph graph;
    for (const char* path : {"/work/textures/old oak.png", "/elsewhere/b.png", "/workshop/c.png"}) {
        graph.setImage(graph.add(NodeKind::Image, {}), library.add(path, coil::Image{1, 1}));
    }
    const std::string text = material_editor::writeMaterial(graph, library, "/work").value_or("");
    std::vector<std::string> asked;
    const Expected<MaterialGraph> back =
        material_editor::readMaterial(text, "/moved", [&asked](const std::string& path) -> ImageId {
            asked.push_back(path);
            return 7;
        });
    ASSERT_TRUE(back.has_value()) << text;
    EXPECT_EQ(asked, (std::vector<std::string>{"/moved/textures/old oak.png", "/elsewhere/b.png",
                                               "/workshop/c.png"}));
    EXPECT_EQ(back->nodes().front().image, 7U);
}

TEST(MaterialFile, RefusesWhatIsNoMaterial) {
    EXPECT_TRUE(read("coil-material 1\r\nnode 1 invert 0 0\r\n\r\n").has_value());
    for (const char* text :
         {"", "hello", "coil-material 2\n", "coil-material 1\nwhat", "coil-material 1\nnode 1",
          "coil-material 1\nnode 1 cheese 0 0", "coil-material 1\nnode 1 invert nan 0",
          "coil-material 1\nnode 1 color 0 0 1 1", "coil-material 1\nnode 1 invert 0 0 extra",
          "coil-material 1\nnode 1 invert 0 0\nnode 1 invert 0 0", "coil-material 1\nlink 1 2 0",
          "coil-material 1\nnode 1 invert 0 0\nlink 1 1 0"}) {
        EXPECT_FALSE(read(text).has_value()) << text;
    }
}

} // namespace
