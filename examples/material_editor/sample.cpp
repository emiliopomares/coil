#include "sample.hpp"

#include "document.hpp"
#include "editor.hpp"
#include "image_library.hpp"
#include "material_graph.hpp"

#include <coil/foundation/geometry.hpp>

#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

namespace material_editor {

namespace {

/// Adds a node with the given settings.
NodeId make(MaterialGraph& graph, NodeKind kind, coil::foundation::Point at,
            std::initializer_list<float> params) {
    const NodeId id = graph.add(kind, at);
    std::size_t index = 0;
    for (const float value : params) {
        graph.setParam(id, index++, value);
    }
    return id;
}

} // namespace

void loadSample(Document& document, Editor& editor, std::string_view folder) {
    const ImageId bricks = editor.loadPicture(std::string{folder} + "/bricks.png").value_or(0);
    const ImageId normals =
        editor.loadPicture(std::string{folder} + "/bricks_normal.png").value_or(0);
    MaterialGraph graph;
    const NodeId tile =
        make(graph, NodeKind::TileOffset, {.x = 0, .y = 125}, {2.0F, 2.0F, 0.0F, 0.0F});
    const NodeId moss = make(graph, NodeKind::Color, {.x = 230, .y = -290}, {0.24F, 0.36F, 0.12F});
    const NodeId wall = make(graph, NodeKind::Image, {.x = 230, .y = 0}, {});
    const NodeId bumps = make(graph, NodeKind::Image, {.x = 230, .y = 250}, {});
    const NodeId noise = make(graph, NodeKind::Noise, {.x = 230, .y = 500}, {4.0F, 5.0F});
    const NodeId patches =
        make(graph, NodeKind::Levels, {.x = 460, .y = 460}, {0.45F, 0.62F, 1.0F});
    const NodeId blend = make(graph, NodeKind::Mix, {.x = 690, .y = -160}, {0.85F});
    const NodeId material = make(graph, NodeKind::Material, {.x = 920, .y = 60}, {0.75F, 0.0F});
    graph.setImage(wall, bricks);
    graph.setImage(bumps, normals);
    for (const Link wire :
         {Link{.from = tile, .to = wall, .inlet = 0}, Link{.from = tile, .to = bumps, .inlet = 0},
          Link{.from = noise, .to = patches, .inlet = 0},
          Link{.from = wall, .to = blend, .inlet = 0}, Link{.from = moss, .to = blend, .inlet = 1},
          Link{.from = patches, .to = blend, .inlet = 2},
          Link{.from = blend, .to = material, .inlet = 0},
          Link{.from = bumps, .to = material, .inlet = 3}}) {
        static_cast<void>(graph.connect(wire.from, wire.to, wire.inlet));
    }
    document.reset(std::move(graph), document.library(), {});
}

} // namespace material_editor
