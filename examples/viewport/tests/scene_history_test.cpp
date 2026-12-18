// SceneHistory: changes of the demo scene taken back and made again.
#include "orbit_camera.hpp"
#include "scene_history.hpp"
#include "scene_outline.hpp"

#include <coil/widgets/tree_view.hpp>

#include <gtest/gtest.h>

#include <optional>
#include <string_view>
#include <vector>

namespace {

using viewport_demo::SceneHistory;
using viewport_demo::SceneObject;

/// The name of the first object under the scene's root.
std::string_view firstName(const std::vector<SceneObject>& scene) {
    return scene.front().children.front().name;
}

/// The first object under the scene's root that has a position, or nullptr.
const SceneObject* firstPlaced(const std::vector<SceneObject>& scene) {
    for (const SceneObject& object : scene.front().children) {
        if (object.position) {
            return &object;
        }
    }
    return nullptr;
}

/// The position of the object with `id`, if it has one.
std::optional<viewport_demo::Vec3> positionOf(const std::vector<SceneObject>& scene,
                                              coil::widgets::TreeItemId id) {
    const SceneObject* const object = viewport_demo::findObject(scene, id);
    return object != nullptr ? object->position : std::nullopt;
}

/// A demo scene whose first object was renamed Moon, as a step of `history`.
void renameFirst(std::vector<SceneObject>& scene, SceneHistory& history) {
    const coil::widgets::TreeItemId first = scene.front().children.front().id;
    history.change("Rename",
                   [&scene, first] { viewport_demo::renameObject(scene, first, "Moon"); });
}

TEST(SceneHistory, UndoPutsTheSceneBackAndShowsIt) {
    std::vector<SceneObject> scene = viewport_demo::demoScene();
    const std::vector<SceneObject> original = scene;
    SceneHistory history{scene};
    int shown = 0;
    history.setOnRestored([&shown] { ++shown; });
    renameFirst(scene, history);
    EXPECT_EQ(firstName(scene), "Moon");
    EXPECT_EQ(history.history().undoLabel(), std::optional<std::string_view>{"Rename"});
    EXPECT_TRUE(history.history().undo());
    EXPECT_EQ(scene, original);
    EXPECT_EQ(shown, 1);
}

TEST(SceneHistory, RedoMakesTheChangeAgainAndShowsIt) {
    std::vector<SceneObject> scene = viewport_demo::demoScene();
    SceneHistory history{scene};
    int shown = 0;
    history.setOnRestored([&shown] { ++shown; });
    renameFirst(scene, history);
    EXPECT_TRUE(history.history().undo());
    EXPECT_TRUE(history.history().redo());
    EXPECT_EQ(firstName(scene), "Moon");
    EXPECT_EQ(shown, 2);
}

TEST(SceneHistory, NoStepWhenNothingChangedAndOneStepForADrag) {
    std::vector<SceneObject> scene = viewport_demo::demoScene();
    SceneHistory history{scene};
    history.change("Nothing", [] {});
    EXPECT_FALSE(history.history().canUndo());
    const SceneObject* const placed = firstPlaced(scene);
    ASSERT_NE(placed, nullptr);
    const coil::widgets::TreeItemId id = placed->id;
    const viewport_demo::Vec3 start = placed->position.value_or(viewport_demo::Vec3{});
    for (int step = 1; step <= 3; ++step) {
        history.change(
            "Move",
            [&scene, id, step] {
                viewport_demo::placeObject(scene, id, {.x = static_cast<float>(step)});
            },
            "move");
    }
    EXPECT_EQ(history.history().undoLabels().size(), 1U);
    EXPECT_TRUE(history.history().undo());
    EXPECT_EQ(positionOf(scene, id), std::optional{start});
}

} // namespace
