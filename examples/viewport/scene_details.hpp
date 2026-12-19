#pragma once

#include "orbit_camera.hpp"
#include "scene_outline.hpp"

#include <coil/render/color.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/tree_view.hpp>

#include <functional>
#include <string>
#include <vector>

namespace viewport_demo {

/// What the details panel does to the scene.
struct SceneEdits {
    std::function<void(coil::widgets::TreeItemId, const std::string&)> rename;
    std::function<void(coil::widgets::TreeItemId, Vec3)> move;
    /// Degrees about X, Y and Z.
    std::function<void(coil::widgets::TreeItemId, Vec3)> turn;
    std::function<void(coil::widgets::TreeItemId, Vec3)> resize;
    std::function<void(coil::widgets::TreeItemId, coil::render::Color)> recolor;
};

/// The properties of the object with `id` in `scene`: "Object" with its name and kind, and
/// "Transform" with its position, rotation (degrees) and scale if it has a position, and "Light"
/// with the colour of a light; nothing for an unknown id. They borrow `scene` and look the object
/// up each time, so it may move around in there.
[[nodiscard]] std::vector<coil::widgets::PropertySection>
detailsOf(const std::vector<SceneObject>& scene, coil::widgets::TreeItemId id,
          const SceneEdits& edits);

} // namespace viewport_demo
