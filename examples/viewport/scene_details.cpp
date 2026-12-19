#include "scene_details.hpp"

#include "content_model.hpp"
#include "orbit_camera.hpp"
#include "scene_outline.hpp"

#include <coil/core/drag.hpp>
#include <coil/render/color.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/number_field.hpp>
#include <coil/widgets/tree_view.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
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

/// A row of three numbers, X, Y and Z, read from object `id` of `scene` with `read` and written
/// through `set`, dragged by `step` a DIP.
coil::widgets::Property vectorRow(std::string name, double step,
                                  const std::vector<SceneObject>& scene,
                                  Vec3 (*read)(const SceneObject&),
                                  const std::function<void(TreeItemId, Vec3)>& set, TreeItemId id) {
    std::vector<NumberFieldOptions> parts{axis("X", 0xC62828FFU), axis("Y", 0x2E7D32FFU),
                                          axis("Z", 0x1565C0FFU)};
    for (NumberFieldOptions& part : parts) {
        part.dragStep = step;
    }
    return {.name = std::move(name),
            .value = coil::widgets::VectorProperty{
                .parts = std::move(parts),
                .get =
                    [&scene, read, id] {
                        const SceneObject* const object = findObject(scene, id);
                        const Vec3 value = object != nullptr ? read(*object) : Vec3{};
                        return std::vector<double>{value.x, value.y, value.z};
                    },
                .set =
                    [set, id](const std::vector<double>& value) {
                        set(id, Vec3{.x = static_cast<float>(value.at(0)),
                                     .y = static_cast<float>(value.at(1)),
                                     .z = static_cast<float>(value.at(2))});
                    }},
            .tooltip = "Drag a number, or click to type it",
            .isEnabled = nullptr};
}

Color lightOf(const std::vector<SceneObject>& scene, TreeItemId id) {
    const SceneObject* const object = findObject(scene, id);
    const std::optional<Color> own = object != nullptr ? object->color : std::nullopt;
    return own.value_or(colorOf(SceneKind::Light).value_or(Color{}));
}

/// A row for a mesh's model or texture: the file name, set by dropping a content card of `kind`.
coil::widgets::Property
assetRow(std::string name, AssetSlot slot, ContentKind kind, const std::vector<SceneObject>& scene,
         const std::function<void(TreeItemId, AssetSlot, const std::string&)>& assign,
         TreeItemId id) {
    return {.name = std::move(name),
            .value = coil::widgets::AssetProperty{
                .get =
                    [&scene, slot, id] {
                        const SceneObject* const object = findObject(scene, id);
                        if (object == nullptr) {
                            return std::string{};
                        }
                        return slot == AssetSlot::Mesh ? object->mesh : object->texture;
                    },
                .accepts =
                    [kind](const coil::core::DragPayload& payload) {
                        const auto* const file = payload.get<ContentFile>();
                        return file != nullptr && file->kind == kind;
                    },
                .set =
                    [assign, slot, id](const coil::core::DragPayload& payload) {
                        if (const auto* const file = payload.get<ContentFile>()) {
                            assign(id, slot, file->path.filename().string());
                        }
                    },
                .clear = [assign, slot, id] { assign(id, slot, std::string{}); }},
            .tooltip = kind == ContentKind::Fbx ? "Drop an FBX file from the File explorer here"
                                                : "Drop a texture from the File explorer here",
            .isEnabled = nullptr};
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
        constexpr double kMoveStep = 0.02;
        constexpr double kTurnStep = 1.0;
        constexpr double kScaleStep = 0.01;
        sections.push_back(
            {.title = "Transform",
             .properties = {
                 vectorRow(
                     "Position", kMoveStep, scene,
                     [](const SceneObject& found) { return found.position.value_or(Vec3{}); },
                     edits.move, id),
                 vectorRow(
                     "Rotation", kTurnStep, scene,
                     [](const SceneObject& found) { return found.rotation; }, edits.turn, id),
                 vectorRow(
                     "Scale", kScaleStep, scene,
                     [](const SceneObject& found) { return found.scale; }, edits.resize, id)}});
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
    if (object->kind == SceneKind::Mesh) {
        sections.push_back(
            {.title = "Mesh",
             .properties = {
                 assetRow("Mesh", AssetSlot::Mesh, ContentKind::Fbx, scene, edits.assign, id),
                 assetRow("Texture", AssetSlot::Texture, ContentKind::Texture, scene, edits.assign,
                          id)}});
    }
    return sections;
}

} // namespace viewport_demo
