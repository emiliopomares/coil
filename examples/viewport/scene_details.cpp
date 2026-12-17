#include "scene_details.hpp"

#include "orbit_camera.hpp"
#include "scene_outline.hpp"

#include <coil/render/color.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/number_field.hpp>
#include <coil/widgets/tree_view.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace viewport_demo {

namespace {

using coil::render::Color;
using coil::widgets::NumberFieldOptions;
using coil::widgets::TreeItemId;

NumberFieldOptions axis(std::string_view name, std::uint32_t color) {
    NumberFieldOptions options;
    options.label = std::string{name};
    options.labelColor = Color::fromHex(color);
    options.dragStep = 0.02;
    return options;
}

Vec3 positionOf(const std::vector<SceneObject>& scene, TreeItemId id) {
    const SceneObject* const object = findObject(scene, id);
    return object != nullptr ? object->position.value_or(Vec3{}) : Vec3{};
}

Color lightOf(const std::vector<SceneObject>& scene, TreeItemId id) {
    const SceneObject* const object = findObject(scene, id);
    const std::optional<Color> own = object != nullptr ? object->color : std::nullopt;
    return own.value_or(colorOf(SceneKind::Light).value_or(Color{}));
}

} // namespace

std::vector<coil::widgets::PropertySection> detailsOf(const std::vector<SceneObject>& scene,
                                                      TreeItemId id, const SceneEdits& edits) {
    const SceneObject* const object = findObject(scene, id);
    if (object == nullptr) {
        return {};
    }
    std::vector<coil::widgets::PropertySection> sections;
    sections.push_back(
        {.title = "Object",
         .properties = {{.name = "Name",
                         .value = coil::widgets::TextProperty{
                             .get =
                                 [&scene, id] {
                                     const SceneObject* const found = findObject(scene, id);
                                     return found != nullptr ? found->name : std::string{};
                                 },
                             .set = [rename = edits.rename,
                                     id](const std::string& name) { rename(id, name); }},
                         .tooltip = {},
                         .isEnabled = nullptr},
                        {.name = "Kind",
                         .value =
                             coil::widgets::TextProperty{
                                 .get = [kind = std::string{nameOf(object->kind)}] { return kind; },
                                 .set = nullptr},
                         .tooltip = {},
                         .isEnabled = nullptr}}});
    if (object->position) {
        sections.push_back(
            {.title = "Transform",
             .properties = {{.name = "Position",
                             .value = coil::widgets::VectorProperty{
                                 .parts = {axis("X", 0xC62828FFU), axis("Y", 0x2E7D32FFU),
                                           axis("Z", 0x1565C0FFU)},
                                 .get =
                                     [&scene, id] {
                                         const Vec3 at = positionOf(scene, id);
                                         return std::vector<double>{at.x, at.y, at.z};
                                     },
                                 .set =
                                     [move = edits.move, id](const std::vector<double>& at) {
                                         move(id, Vec3{.x = static_cast<float>(at.at(0)),
                                                       .y = static_cast<float>(at.at(1)),
                                                       .z = static_cast<float>(at.at(2))});
                                     }},
                             .tooltip = "Drag a number, or click to type it",
                             .isEnabled = nullptr}}});
    }
    if (object->kind == SceneKind::Light) {
        sections.push_back({.title = "Light",
                            .properties = {{.name = "Color",
                                            .value = coil::widgets::ColorProperty{
                                                .hasAlpha = false,
                                                .get = [&scene, id] { return lightOf(scene, id); },
                                                .set = [recolor = edits.recolor,
                                                        id](Color color) { recolor(id, color); }},
                                            .tooltip = {},
                                            .isEnabled = nullptr}}});
    }
    return sections;
}

} // namespace viewport_demo
