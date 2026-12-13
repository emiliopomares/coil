#include "scene_outline.hpp"

#include <coil/render/color.hpp>
#include <coil/widgets/tree_view.hpp>

#include <cstdint>
#include <format>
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
    [[nodiscard]] SceneObject leaf(std::string name, SceneKind kind) {
        return SceneObject{.id = next(), .name = std::move(name), .kind = kind, .children = {}};
    }

    [[nodiscard]] SceneObject group(std::string name, std::vector<SceneObject> children) {
        return SceneObject{.id = next(),
                           .name = std::move(name),
                           .kind = SceneKind::Group,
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
    SceneObject grid = b.leaf("World grid", SceneKind::Grid);
    SceneObject camera = b.leaf("Main camera", SceneKind::Camera);
    SceneObject sun = b.leaf("Sun", SceneKind::Light);
    SceneObject fill = b.leaf("Fill light", SceneKind::Light);
    SceneObject rim = b.leaf("Rim light", SceneKind::Light);
    SceneObject lights = b.group("Lights", {std::move(sun), std::move(fill), std::move(rim)});
    SceneObject terrain = b.leaf("Terrain", SceneKind::Mesh);
    SceneObject water = b.leaf("Water", SceneKind::Mesh);
    SceneObject pine1 = b.leaf("Pine 01", SceneKind::Mesh);
    SceneObject pine2 = b.leaf("Pine 02", SceneKind::Mesh);
    SceneObject oak = b.leaf("Oak 01", SceneKind::Mesh);
    SceneObject trees = b.group("Trees", {std::move(pine1), std::move(pine2), std::move(oak)});
    SceneObject environment =
        b.group("Environment", {std::move(terrain), std::move(water), std::move(trees)});
    SceneObject crate = b.leaf("Crate", SceneKind::Mesh);
    SceneObject barrel = b.leaf("Barrel", SceneKind::Mesh);
    SceneObject pole = b.leaf("Pole", SceneKind::Mesh);
    SceneObject bulb = b.leaf("Bulb", SceneKind::Light);
    SceneObject lamp = b.group("Lamp post", {std::move(pole), std::move(bulb)});
    SceneObject props = b.group("Props", {std::move(crate), std::move(barrel), std::move(lamp)});
    SceneObject wind = b.leaf("Wind", SceneKind::Audio);
    SceneObject birds = b.leaf("Birds", SceneKind::Audio);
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

std::string describe(const SceneObject& object) {
    return std::format("{} ({})", object.name, nameOf(object.kind));
}

} // namespace viewport_demo
