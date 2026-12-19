#pragma once

#include "orbit_camera.hpp"

#include <coil/render/color.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/tree_view.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace viewport_demo {

/// What a scene object is: groups hold others; the rest are things in the scene.
enum class SceneKind : std::uint8_t { Group, Grid, Camera, Light, Mesh, Audio };

/// "group", "grid", "camera", "light", "mesh", "audio".
[[nodiscard]] std::string_view nameOf(SceneKind kind) noexcept;

/// The colour that marks `kind` in the outliner; none for groups.
[[nodiscard]] std::optional<coil::render::Color> colorOf(SceneKind kind) noexcept;

/// An object of the demo scene and the objects under it.
struct SceneObject {
    coil::widgets::TreeItemId id;
    std::string name;
    SceneKind kind = SceneKind::Group;
    /// Where it is in the world; groups have no place of their own.
    std::optional<Vec3> position;
    /// The colour a light shines in; without one, its icon has the colour of its kind.
    std::optional<coil::render::Color> color = std::nullopt;
    /// Turned about X, Y and Z, in that order, in degrees; meaningful only with a position.
    Vec3 rotation{};
    /// Stretched along its own X, Y and Z; meaningful only with a position.
    Vec3 scale{.x = 1.0F, .y = 1.0F, .z = 1.0F};
    /// For meshes: the file names of the FBX model it shows and the texture it wears; empty for
    /// none.
    std::string mesh;
    std::string texture;
    std::vector<SceneObject> children;

    friend bool operator==(const SceneObject&, const SceneObject&) = default;
};

/// The demo scene: one "Scene" root with the world grid, the main camera, lights, an environment,
/// props and audio, some of them nested a few levels deep. Ids are fixed and unique. Every object
/// but the groups and the (endless) world grid has a position within 6 units of the origin.
[[nodiscard]] std::vector<SceneObject> demoScene();

/// The outliner's items for `objects`: their names, with their kind's colour as the swatch.
[[nodiscard]] std::vector<coil::widgets::TreeItem>
outlineOf(const std::vector<SceneObject>& objects);

/// The object with `id` among `objects` and their descendants, or nullptr.
[[nodiscard]] const SceneObject* findObject(const std::vector<SceneObject>& objects,
                                            coil::widgets::TreeItemId id);

/// Gives the object with `id` among `objects` and their descendants another name; nothing for an
/// unknown id.
void renameObject(std::vector<SceneObject>& objects, coil::widgets::TreeItemId id,
                  const std::string& name);

/// Puts the object with `id` among `objects` and their descendants at `position`; nothing for an
/// unknown id.
void placeObject(std::vector<SceneObject>& objects, coil::widgets::TreeItemId id, Vec3 position);

/// The object with `id` among `objects` and their descendants, to change, or nullptr.
[[nodiscard]] SceneObject* findObject(std::vector<SceneObject>& objects,
                                      coil::widgets::TreeItemId id);

/// Gives the object with `id` among `objects` and their descendants a colour; nothing for an
/// unknown id.
void colorObject(std::vector<SceneObject>& objects, coil::widgets::TreeItemId id,
                 coil::render::Color color);

/// Where objects move to: into a group, or beside an object.
struct ScenePlace {
    coil::widgets::TreeItemId target;
    coil::widgets::DropPlace place = coil::widgets::DropPlace::On;
};

/// Whether the objects with `ids`, and what is in them, can move to `to`: not into themselves, not
/// on anything but a group, and not beside the scene's root or away from there.
[[nodiscard]] bool canMove(const std::vector<SceneObject>& scene,
                           const std::vector<coil::widgets::TreeItemId>& ids, ScenePlace to);

/// Moves them, in the order they have in `scene`; pointers to objects are not valid any more.
/// Precondition: canMove().
void moveObjects(std::vector<SceneObject>& scene, const std::vector<coil::widgets::TreeItemId>& ids,
                 ScenePlace to);

/// The objects of `objects` and their descendants that have a position, depth first.
[[nodiscard]] std::vector<const SceneObject*>
placedObjects(const std::vector<SceneObject>& objects);

/// "Sun (light)": the object's name and kind, for the console.
[[nodiscard]] std::string describe(const SceneObject& object);

} // namespace viewport_demo
