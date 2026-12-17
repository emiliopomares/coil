// The demo scene as the outliner shows it.
#include "scene_outline.hpp"

#include <coil/render/color.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/tree_view.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

using coil::widgets::TreeItem;
using coil::widgets::TreeItemId;
using viewport_demo::SceneKind;
using viewport_demo::SceneObject;

/// Every id in `objects` and their descendants, counting `count` as it goes.
void collect(const std::vector<SceneObject>& objects, std::set<std::uint64_t>& ids,
             std::size_t& count) {
    for (const SceneObject& object : objects) {
        ids.insert(object.id.value);
        ++count;
        collect(object.children, ids, count);
    }
}

/// Whether `items` mirror `objects`: same ids, names, kind colours and children, in order.
bool mirrors(const std::vector<TreeItem>& items, const std::vector<SceneObject>& objects) {
    if (items.size() != objects.size()) {
        return false;
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
        const TreeItem& item = items.at(i);
        const SceneObject& object = objects.at(i);
        if (item.id != object.id || item.label != object.name ||
            item.swatch != viewport_demo::colorOf(object.kind) ||
            !mirrors(item.children, object.children)) {
            return false;
        }
    }
    return true;
}

TEST(SceneOutline, TheDemoSceneIsOneSceneRootWithUniqueIds) {
    const std::vector<SceneObject> scene = viewport_demo::demoScene();
    ASSERT_EQ(scene.size(), 1U);
    EXPECT_EQ(scene.front().name, "Scene");
    std::set<std::uint64_t> ids;
    std::size_t count = 0;
    collect(scene, ids, count);
    EXPECT_EQ(ids.size(), count);
    EXPECT_FALSE(ids.contains(0));
    EXPECT_GT(count, 20U);
}

TEST(SceneOutline, TheOutlineMirrorsTheSceneWithKindColours) {
    const std::vector<SceneObject> scene = viewport_demo::demoScene();
    EXPECT_TRUE(mirrors(viewport_demo::outlineOf(scene), scene));
    EXPECT_EQ(viewport_demo::colorOf(SceneKind::Group), std::nullopt) << "groups have no swatch";
    std::set<std::string> colours;
    for (const SceneKind kind : {SceneKind::Grid, SceneKind::Camera, SceneKind::Light,
                                 SceneKind::Mesh, SceneKind::Audio}) {
        const coil::render::Color colour =
            viewport_demo::colorOf(kind).value_or(coil::render::Color{.r = -1, .g = 0, .b = 0});
        EXPECT_GE(colour.r, 0.0F) << "every kind but groups has a colour";
        colours.insert(std::to_string(colour.r) + std::to_string(colour.g) +
                       std::to_string(colour.b));
    }
    EXPECT_EQ(colours.size(), 5U) << "each kind its own colour";
}

TEST(SceneOutline, ObjectsAreFoundAtAnyDepthAndDescribedWithTheirKind) {
    const std::vector<SceneObject> scene = viewport_demo::demoScene();
    const SceneObject& lights = scene.front().children.at(2);
    ASSERT_EQ(lights.name, "Lights");
    const SceneObject* sun = viewport_demo::findObject(scene, lights.children.front().id);
    ASSERT_NE(sun, nullptr);
    EXPECT_EQ(viewport_demo::describe(*sun), "Sun (light)");
    const SceneObject& props = scene.front().children.at(4);
    const SceneObject& bulb = props.children.at(2).children.at(1);
    EXPECT_EQ(viewport_demo::findObject(scene, bulb.id), &bulb) << "three levels down";
    EXPECT_EQ(viewport_demo::findObject(scene, TreeItemId{.value = 999}), nullptr);
    EXPECT_EQ(viewport_demo::describe(scene.front()), "Scene (group)");
}

/// The names in `objects`, depth first, each with a '>' per level.
std::vector<std::string> namesOf(const std::vector<SceneObject>& objects,
                                 const std::string& indent = {}) {
    std::vector<std::string> names;
    for (const SceneObject& object : objects) {
        names.push_back(indent + object.name);
        std::ranges::copy(namesOf(object.children, indent + ">"), std::back_inserter(names));
    }
    return names;
}

SceneObject object(std::uint64_t id, std::string name, SceneKind kind,
                   std::vector<SceneObject> children = {}) {
    return {.id = {.value = id},
            .name = std::move(name),
            .kind = kind,
            .position = {},
            .children = std::move(children)};
}

/// Root (1) > Group (2) > (A (3), Inner (4) > B (5)), C (6).
std::vector<SceneObject> smallScene() {
    return {
        object(1, "Root", SceneKind::Group,
               {object(2, "Group", SceneKind::Group,
                       {object(3, "A", SceneKind::Mesh),
                        object(4, "Inner", SceneKind::Group, {object(5, "B", SceneKind::Mesh)})}),
                object(6, "C", SceneKind::Light)})};
}

constexpr TreeItemId itemId(std::uint64_t value) {
    return TreeItemId{.value = value};
}

TEST(SceneOutline, ObjectsMoveIntoGroupsAndBesideOthers) {
    using coil::widgets::DropPlace;
    using Names = std::vector<std::string>;
    std::vector<SceneObject> scene = smallScene();
    viewport_demo::moveObjects(scene, {itemId(5), itemId(6)}, {.target = itemId(2)});
    EXPECT_EQ(namesOf(scene), (Names{"Root", ">Group", ">>A", ">>Inner", ">>B", ">>C"}));
    viewport_demo::moveObjects(scene, {itemId(6)},
                               {.target = itemId(3), .place = DropPlace::Before});
    EXPECT_EQ(namesOf(scene), (Names{"Root", ">Group", ">>C", ">>A", ">>Inner", ">>B"}));
    viewport_demo::moveObjects(scene, {itemId(3), itemId(6)},
                               {.target = itemId(2), .place = DropPlace::After});
    EXPECT_EQ(namesOf(scene), (Names{"Root", ">Group", ">>Inner", ">>B", ">C", ">A"}));
}

TEST(SceneOutline, MovesThatMakeNoSenseAreRefused) {
    using coil::widgets::DropPlace;
    const std::vector<SceneObject> scene = smallScene();
    EXPECT_FALSE(viewport_demo::canMove(scene, {itemId(2)}, {.target = itemId(4)}))
        << "into what it holds";
    EXPECT_FALSE(viewport_demo::canMove(scene, {itemId(2)}, {.target = itemId(2)}));
    EXPECT_FALSE(viewport_demo::canMove(scene, {itemId(3)}, {.target = itemId(6)}))
        << "a light holds nothing";
    EXPECT_FALSE(viewport_demo::canMove(scene, {itemId(1)}, {.target = itemId(2)}));
    EXPECT_FALSE(viewport_demo::canMove(scene, {itemId(3)},
                                        {.target = itemId(1), .place = DropPlace::After}));
    EXPECT_FALSE(viewport_demo::canMove(scene, {itemId(99)}, {.target = itemId(2)}));
    EXPECT_FALSE(viewport_demo::canMove(scene, {}, {.target = itemId(2)}));
    EXPECT_TRUE(viewport_demo::canMove(scene, {itemId(3)}, {.target = itemId(4)}));
}

} // namespace
