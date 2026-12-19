#pragma once

#include "orbit_camera.hpp"
#include "scene_outline.hpp"

#include <coil/render/color.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/tree_view.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace viewport_demo {

/// What a mesh refers to: its model or its texture.
enum class AssetSlot : std::uint8_t { Mesh, Texture };

/// What the details panel does to the scene.
struct SceneEdits {
    std::function<void(coil::widgets::TreeItemId, const std::string&)> rename;
    std::function<void(coil::widgets::TreeItemId, Vec3)> move;
    /// Degrees about X, Y and Z.
    std::function<void(coil::widgets::TreeItemId, Vec3)> turn;
    std::function<void(coil::widgets::TreeItemId, Vec3)> resize;
    std::function<void(coil::widgets::TreeItemId, coil::render::Color)> recolor;
    /// Sets a mesh's model or texture to a file name; empty for none.
    std::function<void(coil::widgets::TreeItemId, AssetSlot, const std::string&)> assign;
};

/// The properties of the object with `id` in `scene`: "Object" with its name and kind, and
/// "Transform" with its position, rotation (degrees) and scale if it has a position, "Light"
/// with the colour of a light, and "Mesh" with the model (an FBX content card dropped on it) and
/// the texture (a texture card) of a mesh, each cleared by its cross; nothing for an unknown id.
/// They borrow `scene` and look the object up each time, so it may move around in there.
[[nodiscard]] std::vector<coil::widgets::PropertySection>
detailsOf(const std::vector<SceneObject>& scene, coil::widgets::TreeItemId id,
          const SceneEdits& edits);

} // namespace viewport_demo
