// SceneIcons: icons over the 3D view, pinned where the camera shows the scene's objects.
#include "orbit_camera.hpp"
#include "scene_icons.hpp"
#include "scene_outline.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/path.hpp>
#include <coil/widgets/tree_view.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <numbers>
#include <optional>
#include <variant>
#include <vector>

namespace {

using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::FillMesh;
using coil::widgets::TreeItemId;
using viewport_demo::OrbitCamera;
using viewport_demo::SceneIcons;
using viewport_demo::SceneKind;
using viewport_demo::SceneObject;
using viewport_demo::Vec3;

constexpr WindowId kWindow{.value = 1};
constexpr PointerId kMouse{.value = 1};
constexpr Color kAccent = Color::fromHex(0x4C9AFFFFU);

constexpr TreeItemId kLamp{.value = 1};
constexpr TreeItemId kRock{.value = 2};
constexpr TreeItemId kNear{.value = 3};
constexpr TreeItemId kBehind{.value = 4};
constexpr TreeItemId kGroup{.value = 5};

/// The camera of the viewport demo's home view.
OrbitCamera camera() {
    return OrbitCamera{Vec3{}, std::numbers::pi_v<float> / 4.0F, 0.55F, 14.0F};
}

Vec3 lerp(Vec3 a, Vec3 b, float t) {
    return Vec3{
        .x = a.x + ((b.x - a.x) * t), .y = a.y + ((b.y - a.y) * t), .z = a.z + ((b.z - a.z) * t)};
}

SceneObject object(TreeItemId id, SceneKind kind, std::optional<Vec3> position) {
    return SceneObject{.id = id, .name = "x", .kind = kind, .position = position, .children = {}};
}

/// A lamp 2 units up at the origin, a rock on the ground 3 units along x, something halfway
/// between the eye and the rock (so it hides the rock's icon), something behind the camera, and a
/// group with no place.
std::vector<SceneObject> scene() {
    const Vec3 eye = camera().eye();
    const Vec3 rock{.x = 3.0F, .y = 0.0F, .z = 0.0F};
    std::vector<SceneObject> objects;
    objects.push_back(object(kLamp, SceneKind::Light, Vec3{.x = 0.0F, .y = 2.0F, .z = 0.0F}));
    objects.push_back(object(kRock, SceneKind::Mesh, rock));
    objects.push_back(object(kNear, SceneKind::Audio, lerp(eye, rock, 0.5F)));
    objects.push_back(object(kBehind, SceneKind::Camera, lerp(Vec3{}, eye, 2.0F)));
    objects.push_back(object(kGroup, SceneKind::Group, std::nullopt));
    return objects;
}

/// Stands for the 3D view: counts the presses that reach it.
class View final : public Widget {
public:
    explicit View(UiContext& ui)
        : Widget(ui) {}

    Reply onIntent(const RoutedIntent& event) override {
        if (std::holds_alternative<PointerDown>(event.intent())) {
            ++presses;
            return Reply::handled();
        }
        return Reply::unhandled();
    }

    int presses = 0;
};

/// A 400 x 300 view at (0, 0) with the icons over it.
struct Harness {
    Harness() {
        icons = &view.addChild(std::make_unique<SceneIcons>(context, objects, camera));
        icons->setOnSelect([this](TreeItemId id, bool toggled) {
            picked.push_back(id);
            toggles.push_back(toggled);
        });
        EXPECT_TRUE(coil::layout::layoutRoot(view, Size{.width = 400.0F, .height = 300.0F}));
    }

    void press(Point at, coil::platform::KeyModifiers modifiers = {}) {
        static_cast<void>(router.route(PointerDown{.window = kWindow,
                                                   .pointer = kMouse,
                                                   .button = PointerButton::Primary,
                                                   .position = at,
                                                   .modifiers = modifiers}));
    }

    [[nodiscard]] Point centreOf(TreeItemId id) const {
        const std::optional<Point> centre = icons->iconCentre(id);
        EXPECT_TRUE(centre.has_value());
        return centre.value_or(Point{});
    }

    [[nodiscard]] DrawList painted() const {
        DrawList list;
        icons->paintTree(list);
        return list;
    }

    UiContext context;
    std::vector<SceneObject> objects = scene();
    View view{context};
    coil::core::IntentRouter router{context, view.handle()};
    SceneIcons* icons = nullptr;
    std::vector<TreeItemId> picked;
    std::vector<bool> toggles;
};

/// The meshes `list` fills, and how many are in `colour`.
struct Meshes {
    std::size_t count = 0;
    std::size_t inColour = 0;
};

Meshes meshesOf(const DrawList& list, Color colour) {
    Meshes meshes;
    for (const auto& command : list.commands()) {
        if (const auto* mesh = std::get_if<FillMesh>(&command)) {
            ++meshes.count;
            meshes.inColour +=
                std::holds_alternative<Color>(mesh->paint) && std::get<Color>(mesh->paint) == colour
                    ? 1
                    : 0;
        }
    }
    return meshes;
}

TEST(SceneIcons, IconsSitWhereTheCameraShowsTheirObjects) {
    const Harness h;
    const Size size{.width = 400.0F, .height = 300.0F};
    EXPECT_EQ(h.icons->iconCentre(kLamp),
              camera().project(Vec3{.x = 0.0F, .y = 2.0F, .z = 0.0F}, size));
    EXPECT_EQ(h.icons->iconCentre(kBehind), std::nullopt) << "behind the camera";
    EXPECT_EQ(h.icons->iconCentre(kGroup), std::nullopt) << "groups have no place";
}

TEST(SceneIcons, APressOnAnIconPicksItsObjectAndElsewhereReachesTheView) {
    Harness h;
    h.press(h.centreOf(kLamp));
    EXPECT_EQ(h.picked, std::vector<TreeItemId>{kLamp});
    EXPECT_EQ(h.icons->selection(), std::vector<TreeItemId>{kLamp});
    EXPECT_EQ(h.view.presses, 0);
    h.press({.x = 5.0F, .y = 5.0F});
    EXPECT_EQ(h.view.presses, 1) << "orbit and pan still work around the icons";
    EXPECT_EQ(h.picked.size(), 1U);
    const Point edge = h.centreOf(kLamp);
    h.press({.x = edge.x + viewport_demo::kSceneIconRadius - 1.0F, .y = edge.y});
    EXPECT_EQ(h.picked.size(), 2U) << "the whole disc is the icon";
    static_cast<void>(h.router.route(PointerDown{.window = kWindow,
                                                 .pointer = kMouse,
                                                 .button = PointerButton::Secondary,
                                                 .position = h.centreOf(kLamp)}));
    EXPECT_EQ(h.picked.size(), 2U);
    EXPECT_EQ(h.view.presses, 2) << "a right-drag pans even when it starts on an icon";
}

TEST(SceneIcons, ThePlatformsCommandModifierAddsAnIconOrTakesItOut) {
    Harness h;
    h.press(h.centreOf(kLamp));
    const coil::platform::KeyModifiers command = coil::platform::commandModifier();
    h.press(h.centreOf(kNear), command);
    EXPECT_EQ(h.icons->selection(), (std::vector<TreeItemId>{kLamp, kNear}));
    h.press(h.centreOf(kLamp), command);
    EXPECT_EQ(h.icons->selection(), std::vector<TreeItemId>{kNear});
    EXPECT_EQ(h.toggles, (std::vector<bool>{false, true, true}));
    h.press(h.centreOf(kLamp));
    EXPECT_EQ(h.icons->selection(), std::vector<TreeItemId>{kLamp}) << "a plain press: alone";
}

TEST(SceneIcons, ARectangleTakesTheIconsCentredInItNearestFirstAndIsDrawn) {
    const Harness h;
    const Point lamp = h.centreOf(kLamp);
    const coil::foundation::Rect around{.origin = {.x = lamp.x - 2.0F, .y = lamp.y - 2.0F},
                                        .size = {.width = 4.0F, .height = 4.0F}};
    EXPECT_EQ(h.icons->iconsIn(around), std::vector<TreeItemId>{kLamp});
    const std::vector<TreeItemId> all =
        h.icons->iconsIn({.origin = {}, .size = {.width = 400.0F, .height = 300.0F}});
    EXPECT_EQ(all.size(), 3U) << "every icon in view";
    EXPECT_EQ(all.front(), kNear) << "the nearest first";
    const std::size_t before = h.painted().commands().size();
    h.icons->setMarquee(around);
    EXPECT_EQ(h.painted().commands().size(), before + 2U) << "its fill and its border";
    h.icons->setShown(false);
    EXPECT_TRUE(h.icons->iconsIn(around).empty()) << "hidden icons are not taken";
}

TEST(SceneIcons, TheNearerOfTwoOverlappingIconsWins) {
    Harness h;
    const Point rock = h.centreOf(kRock);
    const Point near = h.centreOf(kNear);
    EXPECT_NEAR(rock.x, near.x, 0.01F);
    EXPECT_NEAR(rock.y, near.y, 0.01F);
    EXPECT_EQ(h.icons->iconAt(rock), kNear);
    h.press(rock);
    EXPECT_EQ(h.picked, std::vector<TreeItemId>{kNear});
}

TEST(SceneIcons, EachIconIsADiscARingAndItsShapeRaisedOnesWithAStemAndAFoot) {
    const Harness h;
    // Lamp: stem, foot, disc, ring, shape. Rock and Near: disc, ring, shape (Near is up in the air
    // but between the eye and the ground, so it has a stem too).
    const Meshes plain = meshesOf(h.painted(), kAccent);
    EXPECT_EQ(plain.count, 5U + 3U + 5U);
    EXPECT_EQ(plain.inColour, 0U);
    h.icons->setSelection({kLamp});
    EXPECT_EQ(meshesOf(h.painted(), kAccent).inColour, 3U) << "stem, foot and ring in the accent";
    EXPECT_TRUE(h.picked.empty()) << "setSelection does not report";
    h.icons->setSelection({kLamp, kRock});
    EXPECT_EQ(meshesOf(h.painted(), kAccent).inColour, 4U) << "and the rock's ring";
}

TEST(SceneIcons, HoveringAnIconLightensItsDiscAndShowsAPointingHand) {
    Harness h;
    const DrawList before = h.painted();
    static_cast<void>(h.router.route(
        PointerMove{.window = kWindow, .pointer = kMouse, .position = h.centreOf(kLamp)}));
    EXPECT_FALSE(std::ranges::equal(h.painted().commands(), before.commands()));
    EXPECT_EQ(h.icons->cursor(h.centreOf(kLamp)), coil::platform::CursorShape::PointingHand);
    EXPECT_EQ(h.icons->cursor({.x = 5.0F, .y = 5.0F}), std::nullopt);
}

TEST(SceneIcons, HiddenThereAreNoIconsToSeeOrPress) {
    Harness h;
    h.icons->setShown(false);
    EXPECT_EQ(meshesOf(h.painted(), kAccent).count, 0U) << "no icon, stem or shape";
    EXPECT_EQ(h.icons->iconCentre(kLamp), std::nullopt);
    h.press(
        camera()
            .project(Vec3{.x = 0.0F, .y = 2.0F, .z = 0.0F}, Size{.width = 400.0F, .height = 300.0F})
            .value_or(Point{}));
    EXPECT_EQ(h.view.presses, 1);
    EXPECT_TRUE(h.view.automationSnapshot().children.at(0).info.state.hidden);
    h.icons->setShown(true);
    EXPECT_TRUE(h.icons->iconCentre(kLamp).has_value());
}

/// The node of `id`'s icon among the icons' nodes, if it has one.
std::optional<coil::core::AutomationNode> iconNode(const coil::core::AutomationNode& icons,
                                                   TreeItemId id) {
    const auto found =
        std::ranges::find_if(icons.children, [id](const coil::core::AutomationNode& node) {
            return node.id.value().ends_with(std::format("/icon#{}", id.value));
        });
    return found != icons.children.end() ? std::optional{*found} : std::nullopt;
}

/// The middle of `rect`.
Point middleOf(coil::foundation::Rect rect) {
    return {.x = rect.left() + (rect.size.width / 2.0F),
            .y = rect.top() + (rect.size.height / 2.0F)};
}

TEST(SceneIcons, ShowsItsIconsToAutomationByObject) {
    const Harness h;
    h.icons->setSelection({kLamp});
    const coil::core::AutomationNode icons = h.view.automationSnapshot().children.at(0);
    const std::optional<coil::core::AutomationNode> found = iconNode(icons, kLamp);
    ASSERT_TRUE(found.has_value());
    const coil::core::AutomationNode lamp = found.value_or(coil::core::AutomationNode{});
    EXPECT_EQ(lamp.info.role, coil::core::AutomationRole::Button);
    EXPECT_TRUE(lamp.info.state.selected);
    EXPECT_EQ(middleOf(lamp.bounds), h.centreOf(kLamp));
    EXPECT_FALSE(iconNode(icons, kBehind).has_value()) << "no icon, no node";
    h.icons->setShown(false);
    EXPECT_TRUE(h.view.automationSnapshot().children.at(0).children.empty());
}

TEST(SceneIcons, EveryKindButGroupsHasAShapeInsideTheDisc) {
    const Point centre{.x = 50.0F, .y = 40.0F};
    for (const SceneKind kind : {SceneKind::Grid, SceneKind::Camera, SceneKind::Light,
                                 SceneKind::Mesh, SceneKind::Audio}) {
        const coil::render::Path shape = viewport_demo::iconShape(kind, centre);
        ASSERT_FALSE(shape.empty());
        for (const Point point : shape.points()) {
            EXPECT_LE(std::hypot(point.x - centre.x, point.y - centre.y),
                      viewport_demo::kSceneIconRadius - 2.0F);
        }
    }
    EXPECT_TRUE(viewport_demo::iconShape(SceneKind::Group, centre).empty());
}

} // namespace
