#include "scene_outline.hpp"

#include "orbit_camera.hpp"

#include <coil/foundation/assert.hpp>
#include <coil/render/color.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/tree_view.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace viewport_demo {

namespace {

using coil::render::Color;
using coil::widgets::TreeItemId;

/// Builds objects with ids counted up from 1, in the order they are made.
class SceneBuilder {
public:
    [[nodiscard]] SceneObject leaf(std::string name, SceneKind kind, std::optional<Vec3> position) {
        return SceneObject{.id = next(),
                           .name = std::move(name),
                           .kind = kind,
                           .position = position,
                           .children = {}};
    }

    [[nodiscard]] SceneObject group(std::string name, std::vector<SceneObject> children) {
        return SceneObject{.id = next(),
                           .name = std::move(name),
                           .kind = SceneKind::Group,
                           .position = std::nullopt,
                           .children = std::move(children)};
    }

private:
    [[nodiscard]] TreeItemId next() noexcept { return TreeItemId{.value = m_next++}; }

    std::uint64_t m_next = 1;
};

} // namespace

std::string_view nameOf(SceneKind kind) noexcept {
    switch (kind) {
    case SceneKind::Group:
        return "group";
    case SceneKind::Grid:
        return "grid";
    case SceneKind::Camera:
        return "camera";
    case SceneKind::Light:
        return "light";
    case SceneKind::Mesh:
        return "mesh";
    case SceneKind::Audio:
        return "audio";
    }
    return "";
}

std::optional<Color> colorOf(SceneKind kind) noexcept {
    switch (kind) {
    case SceneKind::Group:
        return std::nullopt;
    case SceneKind::Grid:
        return Color::fromHex(0x546E7AFFU); // blue grey
    case SceneKind::Camera:
        return Color::fromHex(0x00838FFFU); // cyan
    case SceneKind::Light:
        return Color::fromHex(0xF9A825FFU); // yellow
    case SceneKind::Mesh:
        return Color::fromHex(0x3949ABFFU); // indigo
    case SceneKind::Audio:
        return Color::fromHex(0x558B2FFFU); // light green
    }
    return std::nullopt;
}

std::vector<SceneObject> demoScene() {
    SceneBuilder b;
    // Children are made before their group, so a group's id is above its children's: ids only
    // need to be unique.
    SceneObject grid = b.leaf("World grid", SceneKind::Grid, std::nullopt);
    SceneObject camera =
        b.leaf("Main camera", SceneKind::Camera, Vec3{.x = -5.0F, .y = 2.0F, .z = 4.0F});
    SceneObject sun = b.leaf("Sun", SceneKind::Light, Vec3{.x = 2.0F, .y = 5.0F, .z = -3.0F});
    SceneObject fill =
        b.leaf("Fill light", SceneKind::Light, Vec3{.x = -3.0F, .y = 3.0F, .z = 2.0F});
    SceneObject rim = b.leaf("Rim light", SceneKind::Light, Vec3{.x = 3.0F, .y = 3.0F, .z = -4.5F});
    SceneObject lights = b.group("Lights", {std::move(sun), std::move(fill), std::move(rim)});
    SceneObject terrain =
        b.leaf("Terrain", SceneKind::Mesh, Vec3{.x = -1.5F, .y = 0.0F, .z = -1.5F});
    SceneObject water = b.leaf("Water", SceneKind::Mesh, Vec3{.x = 4.0F, .y = 0.0F, .z = 2.0F});
    SceneObject pine1 = b.leaf("Pine 01", SceneKind::Mesh, Vec3{.x = -4.0F, .y = 0.0F, .z = -3.0F});
    SceneObject pine2 = b.leaf("Pine 02", SceneKind::Mesh, Vec3{.x = -5.5F, .y = 0.0F, .z = -0.5F});
    SceneObject oak = b.leaf("Oak 01", SceneKind::Mesh, Vec3{.x = -2.5F, .y = 0.0F, .z = -4.5F});
    SceneObject trees = b.group("Trees", {std::move(pine1), std::move(pine2), std::move(oak)});
    SceneObject environment =
        b.group("Environment", {std::move(terrain), std::move(water), std::move(trees)});
    SceneObject crate = b.leaf("Crate", SceneKind::Mesh, Vec3{.x = 1.0F, .y = 0.5F, .z = 3.0F});
    SceneObject barrel = b.leaf("Barrel", SceneKind::Mesh, Vec3{.x = 2.5F, .y = 0.5F, .z = 4.0F});
    SceneObject pole = b.leaf("Pole", SceneKind::Mesh, Vec3{.x = -0.5F, .y = 1.5F, .z = 5.0F});
    SceneObject bulb = b.leaf("Bulb", SceneKind::Light, Vec3{.x = -0.5F, .y = 3.0F, .z = 5.0F});
    SceneObject lamp = b.group("Lamp post", {std::move(pole), std::move(bulb)});
    SceneObject props = b.group("Props", {std::move(crate), std::move(barrel), std::move(lamp)});
    SceneObject wind = b.leaf("Wind", SceneKind::Audio, Vec3{.x = 0.0F, .y = 4.0F, .z = -5.5F});
    SceneObject birds = b.leaf("Birds", SceneKind::Audio, Vec3{.x = -4.0F, .y = 5.0F, .z = -5.0F});
    SceneObject audio = b.group("Ambience", {std::move(wind), std::move(birds)});
    std::vector<SceneObject> children;
    children.push_back(std::move(grid));
    children.push_back(std::move(camera));
    children.push_back(std::move(lights));
    children.push_back(std::move(environment));
    children.push_back(std::move(props));
    children.push_back(std::move(audio));
    std::vector<SceneObject> roots;
    roots.push_back(b.group("Scene", std::move(children)));
    return roots;
}

std::vector<coil::widgets::TreeItem> outlineOf(const std::vector<SceneObject>& objects) {
    std::vector<coil::widgets::TreeItem> items;
    items.reserve(objects.size());
    for (const SceneObject& object : objects) {
        items.push_back(coil::widgets::TreeItem{.id = object.id,
                                                .label = object.name,
                                                .swatch = colorOf(object.kind),
                                                .children = outlineOf(object.children)});
    }
    return items;
}

const SceneObject* findObject(const std::vector<SceneObject>& objects, TreeItemId id) {
    for (const SceneObject& object : objects) {
        if (object.id == id) {
            return &object;
        }
        if (const SceneObject* found = findObject(object.children, id)) {
            return found;
        }
    }
    return nullptr;
}

void renameObject(std::vector<SceneObject>& objects, TreeItemId id, const std::string& name) {
    for (SceneObject& object : objects) {
        if (object.id == id) {
            object.name = name;
        }
        renameObject(object.children, id, name);
    }
}

SceneObject* findObject(std::vector<SceneObject>& objects, TreeItemId id) {
    for (SceneObject& object : objects) {
        if (object.id == id) {
            return &object;
        }
        if (SceneObject* const found = findObject(object.children, id)) {
            return found;
        }
    }
    return nullptr;
}

void placeObject(std::vector<SceneObject>& objects, TreeItemId id, Vec3 position) {
    for (SceneObject& object : objects) {
        if (object.id == id) {
            object.position = position;
        }
        placeObject(object.children, id, position);
    }
}

void colorObject(std::vector<SceneObject>& objects, TreeItemId id, Color color) {
    for (SceneObject& object : objects) {
        if (object.id == id) {
            object.color = color;
        }
        colorObject(object.children, id, color);
    }
}

namespace {

using Objects = std::vector<SceneObject>;

/// Takes the objects with `ids` out of `objects` and their descendants, and adds them to `taken`.
void take(Objects& objects, const std::vector<TreeItemId>& ids, Objects& taken) {
    Objects left;
    for (SceneObject& object : objects) {
        if (std::ranges::contains(ids, object.id)) {
            taken.push_back(std::move(object)); // With all that is in it, chosen or not.
        } else {
            take(object.children, ids, taken);
            left.push_back(std::move(object));
        }
    }
    objects = std::move(left);
}

/// Puts `moved` at `to`, somewhere in `objects`.
void put(Objects& objects, Objects& moved, ScenePlace to) {
    using coil::widgets::DropPlace;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        SceneObject& object = objects.at(i);
        if (object.id != to.target) {
            put(object.children, moved, to);
            continue;
        }
        Objects& into = to.place == DropPlace::On ? object.children : objects;
        std::size_t at = to.place == DropPlace::After ? i + 1 : i;
        if (to.place == DropPlace::On) {
            at = into.size();
        }
        into.insert(std::next(into.begin(), static_cast<std::ptrdiff_t>(at)),
                    std::make_move_iterator(moved.begin()), std::make_move_iterator(moved.end()));
        moved.clear();
        return;
    }
}

} // namespace

bool canMove(const Objects& scene, const std::vector<TreeItemId>& ids, ScenePlace to) {
    const SceneObject* const target = findObject(scene, to.target);
    const auto isRoot = [&scene](TreeItemId id) {
        return std::ranges::contains(scene, id, &SceneObject::id);
    };
    const bool on = to.place == coil::widgets::DropPlace::On;
    if (target == nullptr || ids.empty() || std::ranges::any_of(ids, isRoot) ||
        (on ? target->kind != SceneKind::Group : isRoot(to.target))) {
        return false;
    }
    return std::ranges::none_of(ids, [&scene, &to](TreeItemId id) {
        const SceneObject* const moved = findObject(scene, id);
        return moved == nullptr || id == to.target ||
               findObject(moved->children, to.target) != nullptr;
    });
}

void moveObjects(Objects& scene, const std::vector<TreeItemId>& ids, ScenePlace to) {
    COIL_EXPECTS(canMove(scene, ids, to));
    Objects moved;
    take(scene, ids, moved);
    put(scene, moved, to);
}

namespace {

void collectPlaced(const std::vector<SceneObject>& objects, std::vector<const SceneObject*>& out) {
    for (const SceneObject& object : objects) {
        if (object.position) {
            out.push_back(&object);
        }
        collectPlaced(object.children, out);
    }
}

} // namespace

std::vector<const SceneObject*> placedObjects(const std::vector<SceneObject>& objects) {
    std::vector<const SceneObject*> placed;
    collectPlaced(objects, placed);
    return placed;
}

std::string describe(const SceneObject& object) {
    return std::format("{} ({})", object.name, nameOf(object.kind));
}

} // namespace viewport_demo
