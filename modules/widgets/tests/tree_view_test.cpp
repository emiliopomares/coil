// TreeView: a hierarchy of rows that fold and unfold, with selection, the keyboard and scrolling.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/tree_view.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::Activate;
using coil::core::AutomationRole;
using coil::core::IntentRouter;
using coil::core::Navigate;
using coil::core::NavigationDirection;
using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::Reply;
using coil::core::Scroll;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::layoutRoot;
using coil::platform::KeyModifiers;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FillMesh;
using coil::render::FillRect;
using coil::render::FillRoundedRect;
using coil::render::testing::FakeTextEngine;
using coil::widgets::TextStyle;
using coil::widgets::TreeItem;
using coil::widgets::TreeItemId;
using coil::widgets::TreeView;
using coil::widgets::TreeViewStyle;

constexpr WindowId kWindow{.value = 1};
constexpr PointerId kMouse{.value = 1};
constexpr Color kSwatch = Color::fromRgba8(0xF2, 0xC2, 0x30);

constexpr TreeItemId kScene{.value = 1};
constexpr TreeItemId kCamera{.value = 2};
constexpr TreeItemId kLights{.value = 3};
constexpr TreeItemId kSun{.value = 4};
constexpr TreeItemId kFill{.value = 5};
constexpr TreeItemId kProps{.value = 6};
constexpr TreeItemId kCrate{.value = 7};
constexpr TreeItemId kLid{.value = 8};
constexpr TreeItemId kNotes{.value = 9};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

Point centre(Rect r) {
    return Point{.x = r.left() + (r.size.width / 2.0F), .y = r.top() + (r.size.height / 2.0F)};
}

/// A widget that draws nothing: the root.
class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

TreeItem leaf(TreeItemId id, std::string label) {
    return TreeItem{.id = id, .label = std::move(label), .swatch = std::nullopt, .children = {}};
}

/// Scene > (Camera, Lights > (Sun, Fill), Props > (Crate > (Lid))), then Notes. Sun has a swatch.
std::vector<TreeItem> scene() {
    TreeItem sun = leaf(kSun, "Sun");
    sun.swatch = kSwatch;
    TreeItem lights{.id = kLights,
                    .label = "Lights",
                    .swatch = std::nullopt,
                    .children = {std::move(sun), leaf(kFill, "Fill")}};
    TreeItem crate{
        .id = kCrate, .label = "Crate", .swatch = std::nullopt, .children = {leaf(kLid, "Lid")}};
    TreeItem props{
        .id = kProps, .label = "Props", .swatch = std::nullopt, .children = {std::move(crate)}};
    TreeItem root{.id = kScene,
                  .label = "Scene",
                  .swatch = std::nullopt,
                  .children = {leaf(kCamera, "Camera"), std::move(lights), std::move(props)}};
    std::vector<TreeItem> roots;
    roots.push_back(std::move(root));
    roots.push_back(leaf(kNotes, "Notes"));
    return roots;
}

/// A 200 x 100 tree (four rows of 24 fit, the fifth partly) with the scene, logging its callbacks.
struct Harness {
    Harness() {
        const auto font = engine.addFont({});
        style = TreeViewStyle{
            .text =
                TextStyle{.font = font, .size = 10.0F, .color = Color::fromRgba8(230, 230, 236)}};
        tree = &root.addChild(TreeView::create(context, engine, style));
        EXPECT_TRUE(tree->setItems(scene()).has_value());
        tree->setOnSelect([this](std::optional<TreeItemId> id) { selections.push_back(id); });
        tree->setOnActivate([this](TreeItemId id) { activations.push_back(id); });
        tree->setOnExpand(
            [this](TreeItemId id, bool expanded) { expansions.emplace_back(id, expanded); });
        EXPECT_TRUE(layoutRoot(root, Size{.width = 200.0F, .height = 100.0F}));
    }

    Reply press(Point at, KeyModifiers modifiers = {}) {
        return router.route(PointerDown{.window = kWindow,
                                        .pointer = kMouse,
                                        .button = PointerButton::Primary,
                                        .position = at,
                                        .modifiers = modifiers});
    }

    void pressArrow(TreeItemId id, KeyModifiers modifiers = {}) {
        const std::optional<Rect> arrow = tree->disclosureBounds(id);
        ASSERT_TRUE(arrow.has_value());
        static_cast<void>(press(centre(arrow.value_or(Rect{})), modifiers));
    }

    void pressLabel(TreeItemId id) {
        const std::optional<Rect> row = tree->rowBounds(id);
        ASSERT_TRUE(row.has_value());
        static_cast<void>(press(centre(row.value_or(Rect{}))));
    }

    Reply key(NavigationDirection direction) {
        return router.route(Navigate{.window = kWindow, .direction = direction});
    }

    [[nodiscard]] DrawList painted() const {
        DrawList list;
        root.paintTree(list);
        return list;
    }

    UiContext context;
    FakeTextEngine engine;
    TreeViewStyle style;
    Box root{context};
    IntentRouter router{context, root.handle()};
    TreeView* tree = nullptr;
    std::vector<std::optional<TreeItemId>> selections;
    std::vector<TreeItemId> activations;
    std::vector<std::pair<TreeItemId, bool>> expansions;
};

TEST(TreeView, StartsFoldedWithARowPerRootIndentedByDepth) {
    const Harness h;
    EXPECT_EQ(h.tree->visibleItems(), (std::vector<TreeItemId>{kScene, kNotes}));
    EXPECT_EQ(h.tree->rowBounds(kScene), std::optional{rect(0, 0, 200, 24)});
    EXPECT_EQ(h.tree->rowBounds(kNotes), std::optional{rect(0, 24, 200, 24)});
    EXPECT_EQ(h.tree->rowBounds(kCamera), std::nullopt) << "inside a folded item";
    EXPECT_EQ(h.tree->disclosureBounds(kScene), std::optional{rect(6, 0, 16, 24)});
    EXPECT_EQ(h.tree->disclosureBounds(kNotes), std::nullopt) << "no children, no arrow";
    EXPECT_EQ(h.tree->depthOf(kLid), std::optional<std::size_t>{3});
    EXPECT_EQ(h.tree->depthOf(TreeItemId{.value = 99}), std::nullopt);
    EXPECT_EQ(h.tree->selected(), std::nullopt);
}

TEST(TreeView, PressingAnArrowFoldsAndUnfoldsAndAltDoesTheWholeSubtree) {
    Harness h;
    h.pressArrow(kScene);
    EXPECT_EQ(h.tree->visibleItems(),
              (std::vector<TreeItemId>{kScene, kCamera, kLights, kProps, kNotes}));
    EXPECT_EQ(h.tree->disclosureBounds(kProps), std::optional{rect(22, 72, 16, 24)})
        << "one level in";
    h.pressArrow(kProps, KeyModifiers{.alt = true});
    EXPECT_EQ(h.tree->visibleItems(),
              (std::vector<TreeItemId>{kScene, kCamera, kLights, kProps, kCrate, kLid, kNotes}));
    h.pressArrow(kScene);
    EXPECT_EQ(h.tree->visibleItems(), (std::vector<TreeItemId>{kScene, kNotes}));
    EXPECT_TRUE(h.tree->isExpanded(kProps)) << "folding an item keeps its descendants' folds";
    EXPECT_EQ(h.expansions, (std::vector<std::pair<TreeItemId, bool>>{
                                {kScene, true}, {kProps, true}, {kCrate, true}, {kScene, false}}));
    EXPECT_TRUE(h.selections.empty()) << "an arrow does not select";
}

TEST(TreeView, PressingARowSelectsItsItemAndBelowTheRowsClearsTheSelection) {
    Harness h;
    h.pressLabel(kNotes);
    h.pressLabel(kNotes);
    EXPECT_EQ(h.tree->selected(), kNotes);
    EXPECT_TRUE(h.press({.x = 100, .y = 80}).isHandled());
    EXPECT_EQ(h.tree->selected(), std::nullopt);
    EXPECT_EQ(h.selections, (std::vector<std::optional<TreeItemId>>{kNotes, std::nullopt}))
        << "choosing the chosen one reports nothing";
    EXPECT_EQ(h.router.focused(), h.tree->handle()) << "a press focuses the tree";
}

TEST(TreeView, FoldingHidesASelectedDescendantAndSelectsTheFoldedItem) {
    Harness h;
    h.tree->select(kSun);
    EXPECT_TRUE(h.tree->isExpanded(kScene) && h.tree->isExpanded(kLights))
        << "select() unfolds the ancestors";
    EXPECT_TRUE(h.selections.empty()) << "select() does not report";
    h.pressArrow(kLights);
    EXPECT_EQ(h.tree->selected(), kLights);
    EXPECT_EQ(h.selections, (std::vector<std::optional<TreeItemId>>{kLights}));
    h.tree->select(TreeItemId{.value = 99});
    EXPECT_EQ(h.tree->selected(), std::nullopt);
}

TEST(TreeView, ArrowKeysWalkTheRowsAndRightAndLeftUnfoldFoldOrMoveLevels) {
    Harness h;
    h.pressLabel(kScene); // focus and select
    using enum NavigationDirection;
    EXPECT_TRUE(h.key(Right).isHandled());
    EXPECT_TRUE(h.tree->isExpanded(kScene));
    EXPECT_EQ(h.tree->selected(), kScene) << "Right on a folded item only unfolds it";
    h.key(Right);
    EXPECT_EQ(h.tree->selected(), kCamera) << "Right on an unfolded item enters it";
    h.key(Down);
    h.key(Right);
    h.key(Right);
    EXPECT_EQ(h.tree->selected(), kSun);
    h.key(Left);
    EXPECT_EQ(h.tree->selected(), kLights) << "Left on a leaf goes to its parent";
    h.key(Left);
    EXPECT_FALSE(h.tree->isExpanded(kLights)) << "Left on an unfolded item folds it";
    h.key(Left);
    EXPECT_EQ(h.tree->selected(), kScene);
    h.key(Up);
    EXPECT_EQ(h.tree->selected(), kScene) << "Up stops at the first row";
    EXPECT_TRUE(h.router.route(Activate{.window = kWindow}).isHandled());
    EXPECT_EQ(h.activations, std::vector<TreeItemId>{kScene});
    static_cast<void>(h.key(Next));
    EXPECT_EQ(h.tree->selected(), kScene) << "Tab leaves the selection alone";
}

TEST(TreeView, UpAndDownWithNothingSelectedStartAtAnEnd) {
    Harness h;
    h.tree->select(std::nullopt);
    static_cast<void>(h.press({.x = 100, .y = 80})); // focus, nothing under the press
    using enum NavigationDirection;
    h.key(Up);
    EXPECT_EQ(h.tree->selected(), kNotes);
    h.key(Down);
    EXPECT_EQ(h.tree->selected(), kNotes) << "Down stops at the last row";
    h.tree->select(std::nullopt);
    h.key(Down);
    EXPECT_EQ(h.tree->selected(), kScene);
}

TEST(TreeView, TheWheelScrollsOnlyWhenTheRowsOverflowAndKeysKeepTheSelectionInView) {
    Harness h;
    EXPECT_FALSE(
        h.router
            .route(Scroll{
                .window = kWindow, .position = {.x = 50, .y = 10}, .deltaX = 0, .deltaY = -1})
            .isHandled())
        << "two rows fit: nothing to scroll";
    h.pressArrow(kScene, KeyModifiers{.alt = true}); // nine rows: 216 DIPs in 100
    static_cast<void>(
        h.router.route(Scroll{.window = kWindow, .position = {.x = 50, .y = 10}, .deltaY = -1}));
    EXPECT_FLOAT_EQ(h.tree->scrollOffset(), 72.0F) << "three rows a step";
    static_cast<void>(
        h.router.route(Scroll{.window = kWindow, .position = {.x = 50, .y = 10}, .deltaY = -1}));
    EXPECT_FLOAT_EQ(h.tree->scrollOffset(), 116.0F) << "no further than the last row";
    EXPECT_EQ(h.tree->rowBounds(kScene), std::optional{rect(0, -116, 200, 24)});
    h.pressLabel(kNotes);
    EXPECT_EQ(h.tree->selected(), kNotes) << "presses land on the scrolled rows";
    h.tree->select(kScene);
    EXPECT_FLOAT_EQ(h.tree->scrollOffset(), 0.0F) << "select() scrolls the row into view";
    h.key(NavigationDirection::Up);
    for (int step = 0; step < 4; ++step) {
        h.key(NavigationDirection::Down);
    }
    EXPECT_EQ(h.tree->selected(), kFill);
    EXPECT_FLOAT_EQ(h.tree->scrollOffset(), 20.0F) << "row 4 (96 to 120) just in view";
    h.tree->setExpanded(kScene, false);
    EXPECT_FLOAT_EQ(h.tree->scrollOffset(), 0.0F) << "folding back keeps the scroll in range";
}

TEST(TreeView, AFilterShowsWhatItAcceptsAndWhereThatIs) {
    const Harness h;
    h.tree->setExpanded(kScene, true);
    const std::vector<TreeItemId> before = h.tree->visibleItems();
    h.tree->setFilter([](const std::string& label) { return label == "Lid" || label == "Lights"; });
    EXPECT_EQ(h.tree->visibleItems(),
              (std::vector<TreeItemId>{kScene, kLights, kProps, kCrate, kLid}));
    ASSERT_TRUE(h.tree->setItems({leaf(kLid, "Cover"), leaf(kFill, "Lid")}).has_value());
    EXPECT_EQ(h.tree->visibleItems(), (std::vector<TreeItemId>{kFill})) << "asked again";
    ASSERT_TRUE(h.tree->setItems(scene()).has_value());
    h.tree->setFilter(nullptr);
    h.tree->setExpanded(kScene, true);
    EXPECT_EQ(h.tree->visibleItems(), before);
}

TEST(TreeView, NothingFoldsWhileFiltered) {
    Harness h;
    h.tree->setFilter([](const std::string& label) { return label == "Lid"; });
    EXPECT_FALSE(h.tree->disclosureBounds(kScene).has_value());
    h.pressLabel(kCrate);
    EXPECT_TRUE(h.key(NavigationDirection::Left).isHandled());
    EXPECT_EQ(h.selections.back(), kProps);
    EXPECT_TRUE(h.key(NavigationDirection::Right).isHandled());
    EXPECT_EQ(h.selections.back(), kCrate);
    EXPECT_TRUE(h.expansions.empty());
}

TEST(TreeView, NewItemsKeepTheFoldsAndSelectionOfItemsStillThere) {
    const Harness h;
    h.tree->select(kSun);
    std::vector<TreeItem> next = scene();
    next.front().children.at(1).children.pop_back(); // Fill goes
    ASSERT_TRUE(h.tree->setItems(next).has_value());
    EXPECT_TRUE(h.tree->isExpanded(kLights));
    EXPECT_EQ(h.tree->selected(), kSun);
    std::vector<TreeItem> without = scene();
    without.front().children.at(1).children.erase(without.front().children.at(1).children.begin());
    ASSERT_TRUE(h.tree->setItems(without).has_value()); // Sun goes
    EXPECT_EQ(h.tree->selected(), std::nullopt);
    EXPECT_EQ(h.tree->visibleItems(),
              (std::vector<TreeItemId>{kScene, kCamera, kLights, kFill, kProps, kNotes}));
    EXPECT_TRUE(h.selections.empty()) << "setItems does not report";
}

/// The fills of `list` in `colour`.
std::size_t fillsOf(const DrawList& list, Color colour) {
    std::size_t count = 0;
    for (const auto& command : list.commands()) {
        if (const auto* fill = std::get_if<FillRect>(&command)) {
            count +=
                std::holds_alternative<Color>(fill->paint) && std::get<Color>(fill->paint) == colour
                    ? 1
                    : 0;
        }
    }
    return count;
}

/// What a frame draws, counted.
struct Counts {
    std::size_t arrows = 0; ///< Meshes: only the fold arrows are paths.
    std::size_t texts = 0;
    bool swatch = false;
};

Counts countsOf(const DrawList& list) {
    Counts counts;
    for (const auto& command : list.commands()) {
        counts.arrows += std::holds_alternative<FillMesh>(command) ? 1 : 0;
        counts.texts += std::holds_alternative<DrawGlyphRun>(command) ? 1 : 0;
        if (const auto* rounded = std::get_if<FillRoundedRect>(&command)) {
            counts.swatch = counts.swatch || (std::holds_alternative<Color>(rounded->paint) &&
                                              std::get<Color>(rounded->paint) == kSwatch);
        }
    }
    return counts;
}

TEST(TreeView, PaintsArrowsSwatchesGuidesAndOnlyTheRowsInView) {
    const Harness h;
    h.tree->select(kSun); // Scene, Camera, Lights, Sun, Fill, Props, Notes: rows 0 to 4 in view
    const DrawList unfocused = h.painted();
    const Counts counts = countsOf(unfocused);
    EXPECT_EQ(counts.arrows, 2U) << "Scene and Lights in view; Props is below it";
    EXPECT_EQ(counts.texts, 5U) << "only rows in view are drawn";
    EXPECT_TRUE(counts.swatch);
    EXPECT_EQ(fillsOf(unfocused, h.style.selectedRow), 1U);
    EXPECT_EQ(fillsOf(unfocused, h.style.guide), 6U)
        << "Camera and Lights once, Sun and Fill twice";
}

TEST(TreeView, PaintsTheHoveredRowAndTheSelectedOneBrighterWhenFocused) {
    Harness h;
    h.pressLabel(kNotes); // focuses the tree
    EXPECT_EQ(fillsOf(h.painted(), h.style.focusedSelectedRow), 1U);
    EXPECT_EQ(fillsOf(h.painted(), h.style.selectedRow), 0U);
    static_cast<void>(h.router.route(
        PointerMove{.window = kWindow,
                    .pointer = kMouse,
                    .position = centre(h.tree->rowBounds(kScene).value_or(Rect{}))}));
    EXPECT_EQ(fillsOf(h.painted(), h.style.hoveredRow), 1U);
    static_cast<void>(h.router.route(
        PointerMove{.window = kWindow, .pointer = kMouse, .position = {.x = 300, .y = 300}}));
    EXPECT_EQ(fillsOf(h.painted(), h.style.hoveredRow), 0U);
}

TEST(TreeView, IsATreeNamedAfterTheSelectedItem) {
    Harness h;
    h.pressLabel(kNotes);
    const coil::core::AutomationNode node = h.root.automationSnapshot().children.at(0);
    EXPECT_EQ(node.info.role, AutomationRole::Tree);
    EXPECT_EQ(node.info.name, "Notes");
    EXPECT_TRUE(node.info.state.focused);
}

/// The node of the part with `segment` among `parts`; fails the test if there is none.
const coil::core::AutomationNode& partNamed(const std::vector<coil::core::AutomationNode>& parts,
                                            std::string_view segment) {
    const auto found =
        std::ranges::find_if(parts, [segment](const coil::core::AutomationNode& node) {
            return node.id.value().ends_with(segment);
        });
    EXPECT_NE(found, parts.end()) << segment;
    return found != parts.end() ? *found : parts.front();
}

TEST(TreeView, ShowsItsRowsToAutomationAsNestedItems) {
    Harness h;
    h.pressArrow(kScene);
    h.pressLabel(kCamera);
    const coil::core::AutomationNode tree = h.root.automationSnapshot().children.at(0);
    ASSERT_EQ(tree.children.size(), 2U) << "Scene and Notes";
    const coil::core::AutomationNode& scene = partNamed(tree.children, "/item#1");
    EXPECT_TRUE(scene.part);
    EXPECT_EQ(scene.info.role, AutomationRole::TreeItem);
    EXPECT_EQ(scene.info.name, "Scene");
    EXPECT_TRUE(scene.info.state.expanded);
    EXPECT_EQ(scene.bounds, h.tree->rowBounds(kScene).value_or(Rect{}));
    // Its arrow, then the rows of its children.
    ASSERT_EQ(scene.children.size(), 4U);
    EXPECT_EQ(scene.children.front().info.name, "Fold");
    EXPECT_EQ(scene.children.front().bounds, h.tree->disclosureBounds(kScene).value_or(Rect{}));
    const coil::core::AutomationNode& camera = partNamed(scene.children, "/item#2");
    EXPECT_TRUE(camera.info.state.selected);
    EXPECT_EQ(camera.info.actions, std::vector<std::string>{"press"});
}

TEST(TreeView, RowsScrolledOutOfViewAreHiddenFromAutomation) {
    Harness h;
    h.pressArrow(kScene);
    h.pressArrow(kProps);
    const coil::core::AutomationNode tree = h.root.automationSnapshot().children.at(0);
    const coil::core::AutomationNode& notes = partNamed(tree.children, "/item#9");
    EXPECT_EQ(notes.info.name, "Notes");
    EXPECT_TRUE(notes.info.state.hidden) << "the sixth row, past the view's 100 DIPs";
    EXPECT_FALSE(partNamed(tree.children, "/item#1").info.state.hidden);
}

/// The whole scene unfolded: Scene, Camera, Lights, Sun, Fill, Props, Crate, Lid, Notes, in a view
/// where all of them fit. Several can be selected, and all renamed.
struct EditHarness {
    UiContext context;
    FakeTextEngine engine;
    Box root{context};
    TreeView* tree = nullptr;
    IntentRouter router{context, root.handle()};
    int selections = 0;
    std::vector<std::pair<TreeItemId, std::string>> renames;

    EditHarness() {
        const TextStyle text{.font = engine.addFont({}), .size = 10.0F};
        tree = &root.addChild(TreeView::create(context, engine, {.text = text},
                                               coil::widgets::SelectionMode::Multiple));
        EXPECT_TRUE(tree->setItems(scene()).has_value());
        for (const TreeItemId id : {kScene, kLights, kProps, kCrate}) {
            tree->setExpanded(id, true);
        }
        tree->setOnSelect([this](std::optional<TreeItemId>) { ++selections; });
        tree->setRename(
            [this](TreeItemId id, const std::string& name) { renames.emplace_back(id, name); },
            nullptr);
        layOut();
    }

    void layOut() {
        EXPECT_TRUE(layoutRoot(root, Size{.width = 200.0F, .height = 240.0F}).has_value());
    }

    void route(const coil::core::Intent& intent) {
        static_cast<void>(router.route(intent));
        layOut();
    }

    void press(TreeItemId id, KeyModifiers modifiers = {}, std::uint32_t clicks = 1) {
        const Point at = centre(tree->rowBounds(id).value_or(Rect{}));
        route(PointerDown{.window = kWindow,
                          .pointer = kMouse,
                          .position = at,
                          .modifiers = modifiers,
                          .clicks = clicks});
    }

    void edit(coil::core::EditAction action) {
        route(coil::core::Edit{.window = kWindow, .action = action});
    }

    void type(const std::string& text) {
        route(coil::core::TextInput{.window = kWindow, .text = text});
    }

    [[nodiscard]] const std::vector<TreeItemId>& selected() const {
        return tree->selection().ids();
    }
};

TEST(TreeView, SeveralItemsAreSelectedByRowsWhateverTheirDepth) {
    using Items = std::vector<TreeItemId>;
    EditHarness h;
    h.press(kLights);
    h.press(kProps, KeyModifiers{.shift = true});
    EXPECT_EQ(h.selected(), (Items{kLights, kSun, kFill, kProps}));
    EXPECT_EQ(h.tree->selected(), kProps);
    h.press(kSun, coil::platform::commandModifier());
    EXPECT_EQ(h.selected(), (Items{kLights, kFill, kProps}));
    EXPECT_EQ(h.tree->selected(), std::nullopt) << "the current item is not selected any more";
    h.edit(coil::core::EditAction::SelectDown);
    EXPECT_EQ(h.selected(), (Items{kSun, kFill}));
    h.edit(coil::core::EditAction::MoveLineEnd);
    EXPECT_EQ(h.selected(), (Items{kNotes}));
    h.edit(coil::core::EditAction::SelectAll);
    EXPECT_EQ(h.selected().size(), 9U);
    h.tree->selectItems({kCamera, TreeItemId{.value = 77}, kLid});
    EXPECT_EQ(h.selected(), (Items{kCamera, kLid}));
    EXPECT_EQ(h.selections, 6) << "not for the app's own change";
}

TEST(TreeView, FoldingMovesTheHiddenPartOfTheSelectionUp) {
    EditHarness h;
    h.tree->selectItems({kSun, kFill, kNotes});
    const Rect arrow = h.tree->disclosureBounds(kLights).value_or(Rect{});
    h.route(PointerDown{.window = kWindow, .pointer = kMouse, .position = centre(arrow)});
    EXPECT_EQ(h.selected(), (std::vector<TreeItemId>{kLights, kNotes}));
}

TEST(TreeView, ADoubleClickOnALabelRenamesIt) {
    EditHarness h;
    h.press(kSun, {}, 2);
    EXPECT_EQ(h.tree->renaming(), kSun);
    h.type("Moon"); // Over the old name, which is selected.
    h.route(Activate{.window = kWindow});
    EXPECT_EQ(h.renames, (std::vector<std::pair<TreeItemId, std::string>>{{kSun, "Moon"}}));
    EXPECT_EQ(h.tree->renaming(), std::nullopt);
    EXPECT_EQ(h.tree->childCount(), 0U) << "the field is gone";
    EXPECT_EQ(h.router.focused(), h.tree->handle());
}

TEST(TreeView, EscapeLeavesTheNameAndAPressElsewhereTakesIt) {
    EditHarness h;
    h.press(kSun, {}, 2);
    h.type("Moon");
    h.route(coil::core::Cancel{.window = kWindow});
    EXPECT_TRUE(h.renames.empty());
    h.press(kFill, {}, 2);
    h.type("Rim");
    h.press(kNotes);
    EXPECT_EQ(h.renames, (std::vector<std::pair<TreeItemId, std::string>>{{kFill, "Rim"}}));
    h.press(kNotes, {}, 2);
    h.route(Activate{.window = kWindow});
    EXPECT_EQ(h.renames.size(), 1U) << "the same name is none";
}

TEST(TreeView, TheAppOpensTheNameFieldItself) {
    EditHarness h;
    const std::optional<coil::core::WidgetHandle> field = h.tree->beginRename(kCamera);
    ASSERT_TRUE(field.has_value());
    EXPECT_EQ(h.tree->beginRename(kSun), std::nullopt) << "one at a time";
    h.layOut();
    EXPECT_TRUE(h.router.setFocus(field.value_or(coil::core::WidgetHandle{})).has_value());
    EXPECT_TRUE(h.tree->setItems({leaf(kNotes, "Notes")}).has_value());
    h.layOut();
    EXPECT_EQ(h.tree->renaming(), std::nullopt) << "its item is gone";
    EXPECT_EQ(h.tree->childCount(), 0U);
    EXPECT_TRUE(h.renames.empty());
}

} // namespace
