// What the details panel shows of a scene object, and what its edits do.
#include "orbit_camera.hpp"
#include "scene_details.hpp"
#include "scene_outline.hpp"

#include <coil/render/color.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/tree_view.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using coil::render::Color;
using coil::widgets::PropertySection;
using coil::widgets::TextProperty;
using coil::widgets::TreeItemId;
using coil::widgets::VectorProperty;
using viewport_demo::SceneEdits;
using viewport_demo::SceneKind;
using viewport_demo::SceneObject;
using viewport_demo::Vec3;

constexpr TreeItemId kRoot{.value = 1};
constexpr TreeItemId kSun{.value = 2};

std::vector<SceneObject> smallScene() {
    return {{.id = kRoot,
             .name = "Scene",
             .kind = SceneKind::Group,
             .position = {},
             .children = {{.id = kSun,
                           .name = "Sun",
                           .kind = SceneKind::Light,
                           .position = Vec3{.x = 1.0F, .y = 2.0F, .z = 3.0F},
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
                                Color color) { viewport_demo::colorObject(scene, id, color); }};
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

TEST(SceneDetails, GroupsHaveNoPositionAndUnknownIdsHaveNothing) {
    std::vector<SceneObject> scene = smallScene();
    const std::vector<PropertySection> group =
        viewport_demo::detailsOf(scene, kRoot, editing(scene));
    ASSERT_EQ(group.size(), 1U);
    EXPECT_EQ(group.at(0).title, "Object");
    EXPECT_TRUE(viewport_demo::detailsOf(scene, TreeItemId{.value = 99}, editing(scene)).empty());
}

} // namespace
