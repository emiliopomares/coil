// What the details panel shows of a scene object, and what its edits do.
#include "content_model.hpp"
#include "orbit_camera.hpp"
#include "scene_details.hpp"
#include "scene_outline.hpp"

#include <coil/core/drag.hpp>
#include <coil/render/color.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/tree_view.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace {

using coil::core::DragPayload;
using coil::render::Color;
using coil::widgets::AssetProperty;
using coil::widgets::PropertySection;
using coil::widgets::TextProperty;
using coil::widgets::TreeItemId;
using coil::widgets::VectorProperty;
using viewport_demo::ContentFile;
using viewport_demo::ContentKind;
using viewport_demo::SceneEdits;
using viewport_demo::SceneKind;
using viewport_demo::SceneObject;
using viewport_demo::Vec3;

constexpr TreeItemId kRoot{.value = 1};
constexpr TreeItemId kSun{.value = 2};
constexpr TreeItemId kRock{.value = 3};

std::vector<SceneObject> smallScene() {
    return {{.id = kRoot,
             .name = "Scene",
             .kind = SceneKind::Group,
             .position = {},
             .children = {{.id = kSun,
                           .name = "Sun",
                           .kind = SceneKind::Light,
                           .position = Vec3{.x = 1.0F, .y = 2.0F, .z = 3.0F},
                           .children = {}},
                          {.id = kRock,
                           .name = "Rock",
                           .kind = SceneKind::Mesh,
                           .position = Vec3{},
                           .children = {}}}}};
}

/// Edits that change `scene`.
SceneEdits editing(std::vector<SceneObject>& scene) {
    return {.rename =
                [&scene](TreeItemId id, const std::string& name) {
                    viewport_demo::renameObject(scene, id, name);
                },
            .move = [&scene](TreeItemId id, Vec3 to) { viewport_demo::placeObject(scene, id, to); },
            .recolor = [&scene](TreeItemId id,
                                Color color) { viewport_demo::colorObject(scene, id, color); },
            .assign =
                [&scene](TreeItemId id, viewport_demo::AssetSlot slot, const std::string& file) {
                    if (SceneObject* const object = viewport_demo::findObject(scene, id)) {
                        (slot == viewport_demo::AssetSlot::Mesh ? object->mesh : object->texture) =
                            file;
                    }
                },
            .setAxis =
                [&scene](const std::vector<TreeItemId>& ids, viewport_demo::TransformPart /*part*/,
                         std::size_t axis, float value) {
                    for (const TreeItemId id : ids) {
                        if (SceneObject* const object = viewport_demo::findObject(scene, id)) {
                            Vec3 at = object->position.value_or(Vec3{});
                            const std::array<float*, 3> axes{&at.x, &at.y, &at.z};
                            *axes.at(axis) = value;
                            object->position = at;
                        }
                    }
                }};
}

TEST(SceneDetails, AnObjectHasANameAKindAndAPosition) {
    std::vector<SceneObject> scene = smallScene();
    const std::vector<PropertySection> sections =
        viewport_demo::detailsOf(scene, kSun, editing(scene));
    ASSERT_EQ(sections.size(), 3U);
    const auto& object = sections.at(0).properties;
    ASSERT_EQ(object.size(), 2U);
    EXPECT_EQ(std::get<TextProperty>(object.at(0).value).get(), "Sun");
    EXPECT_EQ(std::get<TextProperty>(object.at(1).value).get(), "light");
    EXPECT_FALSE(std::get<TextProperty>(object.at(1).value).set) << "the kind is fixed";
    const auto& position = std::get<VectorProperty>(sections.at(1).properties.at(0).value);
    EXPECT_EQ(position.get(), (std::vector<double>{1.0, 2.0, 3.0}));
}

TEST(SceneDetails, ALightHasAColourThatStartsAsThatOfItsKind) {
    std::vector<SceneObject> scene = smallScene();
    const std::vector<PropertySection> sections =
        viewport_demo::detailsOf(scene, kSun, editing(scene));
    ASSERT_EQ(sections.size(), 3U);
    const auto& color =
        std::get<coil::widgets::ColorProperty>(sections.at(2).properties.at(0).value);
    EXPECT_EQ(color.get(), viewport_demo::colorOf(SceneKind::Light));
    color.set(Color::fromHex(0x3366FFFFU));
    EXPECT_EQ(scene.at(0).children.at(0).color, Color::fromHex(0x3366FFFFU));
    EXPECT_EQ(color.get(), Color::fromHex(0x3366FFFFU));
}

TEST(SceneDetails, EditsReachTheObjectWhereverItIs) {
    std::vector<SceneObject> scene = smallScene();
    const std::vector<PropertySection> sections =
        viewport_demo::detailsOf(scene, kSun, editing(scene));
    ASSERT_EQ(sections.size(), 3U);
    // It moves to the top: pointers to it are not valid any more.
    const SceneObject sun = scene.at(0).children.at(0);
    scene.at(0).children.clear();
    scene.insert(scene.begin(), sun);
    std::get<TextProperty>(sections.at(0).properties.at(0).value).set("Moon");
    const auto& position = std::get<VectorProperty>(sections.at(1).properties.at(0).value);
    position.set({4.0, 5.0, 6.0});
    EXPECT_EQ(scene.at(0).name, "Moon");
    EXPECT_EQ(scene.at(0).position, (Vec3{.x = 4.0F, .y = 5.0F, .z = 6.0F}));
    EXPECT_EQ(position.get(), (std::vector<double>{4.0, 5.0, 6.0}));
}

TEST(SceneDetails, AMeshTakesAnFbxModelAndATextureDroppedOnItsFields) {
    std::vector<SceneObject> scene = smallScene();
    const std::vector<PropertySection> sections =
        viewport_demo::detailsOf(scene, kRock, editing(scene));
    ASSERT_EQ(sections.size(), 3U);
    EXPECT_EQ(sections.at(2).title, "Mesh");
    const auto& model = std::get<AssetProperty>(sections.at(2).properties.at(0).value);
    const auto& texture = std::get<AssetProperty>(sections.at(2).properties.at(1).value);
    const DragPayload crate{"",
                            ContentFile{.path = "/content/crate.fbx", .kind = ContentKind::Fbx}};
    const DragPayload logo{"",
                           ContentFile{.path = "/content/logo.png", .kind = ContentKind::Texture}};
    EXPECT_TRUE(model.accepts(crate));
    EXPECT_FALSE(model.accepts(logo)) << "a texture is no model";
    EXPECT_FALSE(texture.accepts(crate));
    EXPECT_FALSE(texture.accepts(DragPayload{"7", 7})) << "nor anything else";
    model.set(crate);
    texture.set(logo);
    EXPECT_EQ(model.get(), "crate.fbx");
    EXPECT_EQ(texture.get(), "logo.png");
    texture.clear();
    EXPECT_EQ(texture.get(), "");
    const SceneObject* const rock = viewport_demo::findObject(scene, kRock);
    ASSERT_NE(rock, nullptr);
    EXPECT_EQ(rock->mesh, "crate.fbx");
}

TEST(SceneDetails, SeveralObjectsShowWhatTheyShareAndDashesWhereTheyDiffer) {
    std::vector<SceneObject> scene = smallScene();
    // The sun at (1, 2, 3), the rock at (0, 0, 0) but for its Z.
    viewport_demo::findObject(scene, kRock)->position = Vec3{.x = 0.0F, .y = 0.0F, .z = 3.0F};
    const std::vector<PropertySection> sections =
        viewport_demo::detailsOfMany(scene, {kRock, kSun}, editing(scene));
    ASSERT_EQ(sections.size(), 2U);
    EXPECT_EQ(std::get<TextProperty>(sections.at(0).properties.at(0).value).get(), "2 objects");
    const auto& position = std::get<VectorProperty>(sections.at(1).properties.at(0).value);
    EXPECT_EQ(position.get(), (std::vector<double>{1.0, 2.0, 3.0})) << "the last, current one";
    EXPECT_EQ(position.mixed(), (std::vector<bool>{true, true, false}));
    ASSERT_TRUE(position.setPart);
    position.setPart(1, 5.0);
    EXPECT_EQ(position.mixed(), (std::vector<bool>{true, false, false}));
    EXPECT_EQ(viewport_demo::findObject(scene, kRock)->position,
              (Vec3{.x = 0.0F, .y = 5.0F, .z = 3.0F}))
        << "only Y, for both";
}

TEST(SceneDetails, SeveralObjectsWithoutPlacesShareNoTransform) {
    std::vector<SceneObject> scene = smallScene();
    const std::vector<PropertySection> sections =
        viewport_demo::detailsOfMany(scene, {kRoot, kSun}, editing(scene));
    ASSERT_EQ(sections.size(), 1U) << "the group has no place";
    EXPECT_TRUE(
        viewport_demo::detailsOfMany(scene, {TreeItemId{.value = 99}}, editing(scene)).empty());
}

TEST(SceneDetails, GroupsHaveNoPositionAndUnknownIdsHaveNothing) {
    std::vector<SceneObject> scene = smallScene();
    const std::vector<PropertySection> group =
        viewport_demo::detailsOf(scene, kRoot, editing(scene));
    ASSERT_EQ(group.size(), 1U);
    EXPECT_EQ(group.at(0).title, "Object");
    EXPECT_TRUE(viewport_demo::detailsOf(scene, TreeItemId{.value = 99}, editing(scene)).empty());
}

} // namespace
