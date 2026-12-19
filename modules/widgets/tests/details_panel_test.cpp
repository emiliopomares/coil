// Expander, and DetailsPanel: properties described by the app, shown and edited.
#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/asset_field.hpp>
#include <coil/widgets/color_model.hpp>
#include <coil/widgets/color_picker.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/expander.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/popup.hpp>
#include <coil/widgets/theme.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using coil::core::IntentRouter;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::testing::FakeTextEngine;
using coil::widgets::DetailsPanel;
using coil::widgets::Expander;
using coil::widgets::PropertySection;
using coil::widgets::Theme;

Point centre(Rect r) {
    return {.x = r.left() + (r.size.width / 2.0F), .y = r.top() + (r.size.height / 2.0F)};
}

void click(IntentRouter& router, Point at) {
    static_cast<void>(router.route(
        coil::core::PointerDown{.window = {}, .pointer = {}, .position = at, .modifiers = {}}));
    static_cast<void>(
        router.route(coil::core::PointerUp{.window = {}, .pointer = {}, .position = at}));
}

TEST(Expander, AClickOnItsHeaderFoldsItsContentAway) {
    UiContext context;
    FakeTextEngine engine;
    const Theme theme{.font = engine.addFont({})};
    auto made = Expander::create(context, engine, theme.expanderStyle(), "Transform");
    ASSERT_TRUE(made.has_value());
    Expander& expander = **made;
    expander.setContent(coil::widgets::Label::create(context, engine, theme.textStyle(), "Inside")
                            .value_or(nullptr));
    std::vector<bool> toggles;
    expander.setOnToggle([&toggles](bool expanded) { toggles.push_back(expanded); });
    const auto constraints = coil::layout::BoxConstraints::create(0, 200, 0, 500)
                                 .value_or(coil::layout::BoxConstraints{});
    const float open = expander.measure(constraints).height;
    EXPECT_GT(open, theme.rowHeight);
    ASSERT_TRUE(coil::layout::layoutRoot(expander, {.width = 200.0F, .height = open}).has_value());
    IntentRouter router{context, expander.handle()};
    click(router, centre(expander.headerBounds()));
    EXPECT_FALSE(expander.isExpanded());
    EXPECT_EQ(expander.measure(constraints).height, theme.rowHeight);
    expander.setExpanded(true);
    EXPECT_EQ(expander.measure(constraints).height, open);
    EXPECT_EQ(toggles, (std::vector<bool>{false})) << "not for the app's own change";
}

/// "Transform" over a label, with the theme's motion of 120 ms and a frame every 10 ms.
struct MovingExpander {
    MovingExpander() {
        context.setFrameScheduler(&frames);
        auto made = Expander::create(context, engine, theme.expanderStyle(), "Transform");
        EXPECT_TRUE(made.has_value());
        expander = std::move(made).value_or(nullptr);
        content = &expander->setContent(
            coil::widgets::Label::create(context, engine, theme.textStyle(), "Inside")
                .value_or(nullptr));
        router = std::make_unique<IntentRouter>(context, expander->handle());
    }

    /// Its height after `time`, having rendered a frame.
    float after(std::chrono::milliseconds time) {
        EXPECT_TRUE(clock.advance(time).has_value());
        const float height = expander
                                 ->measure(coil::layout::BoxConstraints::create(0, 200, 0, 500)
                                               .value_or(coil::layout::BoxConstraints{}))
                                 .height;
        EXPECT_TRUE(coil::layout::layoutRoot(*expander, {.width = 200.0F, .height = height}));
        frames.frameRendered();
        return height;
    }

    coil::platform::testing::FakeClock clock;
    coil::platform::FrameScheduler frames{clock, std::chrono::milliseconds{10}};
    UiContext context;
    FakeTextEngine engine;
    Theme theme{.font = engine.addFont({})};
    std::unique_ptr<Expander> expander;
    Widget* content = nullptr;
    std::unique_ptr<IntentRouter> router;
};

TEST(Expander, FoldsOverSomeTimeAndCanTurnBackOnTheWay) {
    using std::chrono::milliseconds;
    MovingExpander m;
    const float open = m.after(milliseconds{0});
    EXPECT_EQ(m.frames.waitBudget(), std::nullopt) << "at rest";
    click(*m.router, centre(m.expander->headerBounds()));
    EXPECT_FALSE(m.expander->isExpanded());
    const float half = m.after(milliseconds{60});
    EXPECT_LT(half, open);
    EXPECT_GT(half, m.theme.rowHeight);
    EXPECT_EQ(m.frames.waitBudget(), milliseconds{10}) << "it goes on";
    EXPECT_FLOAT_EQ(m.after(milliseconds{60}), m.theme.rowHeight);
    EXPECT_FALSE(m.content->isVisible());
    EXPECT_EQ(m.frames.waitBudget(), std::nullopt);
    click(*m.router, centre(m.expander->headerBounds()));
    EXPECT_TRUE(m.content->isVisible());
    const float back = m.after(milliseconds{60});
    click(*m.router, centre(m.expander->headerBounds()));
    EXPECT_FLOAT_EQ(m.after(milliseconds{0}), back) << "from where it was";
    EXPECT_FLOAT_EQ(m.after(milliseconds{120}), m.theme.rowHeight);
}

/// What the panel edits.
struct Lamp {
    std::string name = "Lamp";
    bool on = false;
    double power = 10.0;
    std::vector<double> place{1.0, 2.0, 3.0};
    std::size_t kind = 1;
};

/// Widgets of `role` under `widget`, in order.
void collect(Widget& widget, coil::core::AutomationRole role, std::vector<Widget*>& found) {
    if (widget.automationSnapshot().info.role == role) {
        found.push_back(&widget);
    }
    for (std::size_t i = 0; i < widget.childCount(); ++i) {
        collect(widget.childAt(i), role, found);
    }
}

struct Harness {
    UiContext context;
    FakeTextEngine engine;
    Theme theme{.font = engine.addFont({})};
    coil::widgets::Panel root{context};
    DetailsPanel* panel = &root.addChild(
        std::make_unique<DetailsPanel>(context, engine, nullptr, root, theme.detailsStyle()));
    IntentRouter router{context, root.handle()};
    Lamp lamp;
    std::vector<std::string> commits;

    Harness() {
        panel->setOnCommit([this](const std::string& name) { commits.push_back(name); });
    }

    std::vector<PropertySection> sections() {
        using namespace coil::widgets;
        return {
            {.title = "Lamp",
             .properties = {{.name = "Name",
                             .value = TextProperty{
                                 .get = [this] { return lamp.name; },
                                 .set = [this](const std::string& name) { lamp.name = name; }},
                             .tooltip = "What it is called",
                             .isEnabled = {}},
                            {.name = "On",
                             .value = BoolProperty{.get = [this] { return lamp.on; },
                                                   .set = [this](bool on) { lamp.on = on; }},
                             .tooltip = {},
                             .isEnabled = {}},
                            {.name = "Power",
                             .value = NumberProperty{
                                 .options = {.decimals = 1},
                                 .get = [this] { return lamp.power; },
                                 .set = [this](double power) { lamp.power = power; }},
                             .tooltip = {},
                             .isEnabled = [this] { return lamp.on; }}}},
            {.title = "Transform",
             .properties = {
                 {.name = "Place",
                  .value = VectorProperty{
                      .parts = {{}, {}, {}},
                      .get = [this] { return lamp.place; },
                      .set = [this](const std::vector<double>& place) { lamp.place = place; }},
                  .tooltip = {},
                  .isEnabled = {}},
                 {.name = "Kind",
                  .value = ChoiceProperty{.options = {"Spot", "Bulb"},
                                          .get = [this] { return lamp.kind; },
                                          .set = [this](std::size_t kind) { lamp.kind = kind; }},
                  .tooltip = {},
                  .isEnabled = {}}}}};
    }

    void show(const std::vector<PropertySection>& what) {
        EXPECT_TRUE(panel->setSections(what).has_value());
        layOut();
    }

    void layOut() {
        EXPECT_TRUE(
            coil::layout::layoutRoot(root, {.width = 400.0F, .height = 400.0F}).has_value());
    }

    /// The `index`th widget of `role` in the panel; the panel itself if there is none.
    [[nodiscard]] Widget& find(coil::core::AutomationRole role, std::size_t index) const {
        std::vector<Widget*> found;
        collect(*panel, role, found);
        EXPECT_LT(index, found.size());
        return index < found.size() ? *found.at(index) : *panel;
    }

    void clickOn(coil::core::AutomationRole role, std::size_t index) {
        click(router, centre(find(role, index).bounds()));
        layOut();
    }

    /// Types `text` over what the focused field holds, and commits it.
    void type(const std::string& text) {
        static_cast<void>(router.route(
            coil::core::Edit{.window = {}, .action = coil::core::EditAction::SelectAll}));
        static_cast<void>(router.route(coil::core::TextInput{.window = {}, .text = text}));
        static_cast<void>(router.route(coil::core::Activate{}));
    }
};

using coil::core::AutomationRole;

TEST(DetailsPanel, ShowsTheValuesAndWritesWhatIsEdited) {
    Harness h;
    h.show(h.sections());
    h.clickOn(AutomationRole::TextField, 0);
    h.type("Sun");
    EXPECT_EQ(h.lamp.name, "Sun");
    h.clickOn(AutomationRole::CheckBox, 0);
    EXPECT_TRUE(h.lamp.on);
    h.clickOn(AutomationRole::TextField, 1);
    h.type("12.5");
    EXPECT_EQ(h.lamp.power, 12.5);
    h.clickOn(AutomationRole::TextField, 3);
    h.type("-4");
    EXPECT_EQ(h.lamp.place, (std::vector<double>{1.0, -4.0, 3.0}));
    EXPECT_EQ(h.commits, (std::vector<std::string>{"Name", "On", "Power", "Place"}));
}

TEST(DetailsPanel, OnePropertyDecidesWhetherAnotherIsEnabled) {
    Harness h;
    h.show(h.sections());
    EXPECT_FALSE(h.find(AutomationRole::TextField, 1).isEnabled());
    h.clickOn(AutomationRole::CheckBox, 0);
    EXPECT_TRUE(h.find(AutomationRole::TextField, 1).isEnabled());
}

TEST(DetailsPanel, AChoiceOpensItsListOverTheWindow) {
    Harness h;
    h.show(h.sections());
    EXPECT_EQ(h.root.childCount(), 2U) << "the panel and the list";
    // The headers of both sections come before it.
    Widget& kind = h.find(AutomationRole::Button, 2);
    EXPECT_EQ(kind.automationSnapshot().info.name, "Bulb");
    click(h.router, centre(kind.bounds()));
    static_cast<void>(h.router.route(
        coil::core::Navigate{.window = {}, .direction = coil::core::NavigationDirection::Up}));
    static_cast<void>(h.router.route(coil::core::Activate{}));
    EXPECT_EQ(h.lamp.kind, 0U);
    EXPECT_EQ(h.commits, (std::vector<std::string>{"Kind"}));
    h.show({});
    EXPECT_EQ(h.root.childCount(), 1U) << "its list went with it";
    EXPECT_EQ(h.panel->childCount(), 0U);
}

TEST(DetailsPanel, RefreshShowsTheDataButLeavesWhatIsBeingTyped) {
    Harness h;
    h.show(h.sections());
    h.lamp.name = "Moon";
    h.lamp.on = true;
    h.panel->refresh();
    const auto value = [&h](AutomationRole role) {
        return h.find(role, 0).automationSnapshot().info.value;
    };
    EXPECT_EQ(value(AutomationRole::TextField), coil::core::AutomationValue{std::string{"Moon"}});
    EXPECT_EQ(value(AutomationRole::CheckBox), coil::core::AutomationValue{true});
    h.clickOn(AutomationRole::TextField, 0);
    static_cast<void>(h.router.route(coil::core::TextInput{.window = {}, .text = "St"}));
    h.lamp.name = "Mars";
    h.panel->refresh();
    EXPECT_EQ(value(AutomationRole::TextField), coil::core::AutomationValue{std::string{"MoonSt"}});
}

TEST(DetailsPanel, SectionsStayFoldedWhenSomethingElseIsShown) {
    Harness h;
    h.show(h.sections());
    h.clickOn(AutomationRole::Button, 0);
    h.show(h.sections());
    std::vector<Widget*> headers;
    collect(*h.panel, AutomationRole::Button, headers);
    ASSERT_EQ(headers.size(), 3U);
    EXPECT_FALSE(headers.at(0)->automationSnapshot().info.state.expanded);
    EXPECT_TRUE(headers.at(1)->automationSnapshot().info.state.expanded);
}

TEST(DetailsPanel, WithoutASetterAValueIsOnlyShown) {
    Harness h;
    h.show({{.title = "Info",
             .properties = {{.name = "Place",
                             .value =
                                 coil::widgets::VectorProperty{
                                     .parts = {}, .get = [&h] { return h.lamp.place; }, .set = {}},
                             .tooltip = {},
                             .isEnabled = {}}}}});
    EXPECT_EQ(h.find(AutomationRole::Label, 2).automationSnapshot().info.name, "1.00, 2.00, 3.00")
        << "after the section's title and the property's name";
}

TEST(DetailsPanel, AColourIsChosenInAPopupThatGoesWithIt) {
    Harness h;
    auto color = coil::render::Color::fromHex(0xFF0000FFU);
    h.show({{.title = "Light",
             .properties = {{.name = "Color",
                             .value = coil::widgets::ColorProperty{
                                 .hasAlpha = false,
                                 .get = [&color] { return color; },
                                 .set = [&color](coil::render::Color to) { color = to; }},
                             .tooltip = {},
                             .isEnabled = {}}}}});
    ASSERT_EQ(h.root.childCount(), 2U);
    h.clickOn(AutomationRole::Button, 1); // After the section's header.
    const auto& popup = dynamic_cast<const coil::widgets::Popup&>(h.root.childAt(1));
    ASSERT_TRUE(popup.isOpen());
    const auto& picker = dynamic_cast<const coil::widgets::ColorPicker&>(popup.childAt(0));
    click(h.router, centre(picker.areaBounds()));
    EXPECT_EQ(coil::widgets::hexOf(color, false), "#804040");
    EXPECT_EQ(h.commits, (std::vector<std::string>{"Color"}));
    h.show({});
    EXPECT_EQ(h.root.childCount(), 1U);
}

/// The first AssetField under `widget`, if any.
coil::widgets::AssetField* assetFieldIn(Widget& widget) {
    if (auto* const field = dynamic_cast<coil::widgets::AssetField*>(&widget)) {
        return field;
    }
    for (std::size_t i = 0; i < widget.childCount(); ++i) {
        if (coil::widgets::AssetField* const field = assetFieldIn(widget.childAt(i))) {
            return field;
        }
    }
    return nullptr;
}

/// A "Texture" row of an AssetProperty over `texture` that takes strings.
std::vector<PropertySection> textureRow(std::string& texture) {
    return {{.title = "Look",
             .properties = {{.name = "Texture",
                             .value = coil::widgets::AssetProperty{
                                 .get = [&texture] { return texture; },
                                 .accepts =
                                     [](const coil::core::DragPayload& payload) {
                                         return payload.get<std::string>() != nullptr;
                                     },
                                 .set =
                                     [&texture](const coil::core::DragPayload& payload) {
                                         texture = *payload.get<std::string>();
                                     },
                                 .clear = [&texture] { texture.clear(); }},
                             .tooltip = {},
                             .isEnabled = {}}}}};
}

TEST(DetailsPanel, AnAssetDroppedOnItsFieldIsSetAndShown) {
    Harness h;
    std::string texture;
    h.show(textureRow(texture));
    coil::widgets::AssetField* const field = assetFieldIn(*h.panel);
    ASSERT_NE(field, nullptr);
    EXPECT_EQ(field->shown(), "");
    const coil::core::DragEvent rock{.payload = {"rock.png", std::string{"rock.png"}},
                                     .position = {}};
    EXPECT_FALSE(field->dragOver({.payload = {"7", 7}, .position = {}}))
        << "not what the property takes";
    ASSERT_TRUE(field->dragOver(rock));
    field->takeDrop(rock);
    EXPECT_EQ(texture, "rock.png");
    EXPECT_EQ(field->shown(), "rock.png") << "the panel shows the data again";
    EXPECT_EQ(h.commits, std::vector<std::string>{"Texture"});
}

TEST(DetailsPanel, AnAssetFieldsCrossClearsIt) {
    Harness h;
    std::string texture = "rock.png";
    h.show(textureRow(texture));
    coil::widgets::AssetField* const field = assetFieldIn(*h.panel);
    ASSERT_NE(field, nullptr);
    click(h.router, field->toRoot(centre(field->clearBounds().value_or(Rect{}))));
    EXPECT_EQ(texture, "");
    EXPECT_EQ(field->shown(), "");
    EXPECT_EQ(h.commits, std::vector<std::string>{"Texture"});
}

TEST(DetailsPanel, AnEditorOfTheAppsOwnIsReadAgainAndReportsItsEdits) {
    Harness h;
    std::string shownByIt;
    coil::widgets::CustomEditing given;
    h.show({{.title = "Own",
             .properties = {
                 {.name = "Mood",
                  .value = coil::widgets::CustomProperty{
                      .make = [&given, &h](const coil::widgets::CustomEditing& editing)
                          -> coil::foundation::Expected<std::unique_ptr<Widget>> {
                          given = editing;
                          return std::make_unique<coil::widgets::Panel>(h.context);
                      },
                      .read = [&shownByIt, &h](Widget& /*made*/) { shownByIt = h.lamp.name; }},
                  .tooltip = {},
                  .isEnabled = {}}}}});
    EXPECT_EQ(shownByIt, h.lamp.name) << "read when shown";
    h.lamp.name = "Comet";
    given.changed();
    EXPECT_EQ(shownByIt, "Comet") << "a step of its edit shows the data again";
    given.committed();
    EXPECT_EQ(h.commits, std::vector<std::string>{"Mood"});
}

TEST(DetailsPanel, WhatCannotBeMadeIsAnErrorAndLeavesNothing) {
    Harness h;
    h.show(h.sections());
    const std::vector<PropertySection> broken{
        {.title = "Custom",
         .properties = {{.name = "Thing",
                         .value =
                             coil::widgets::CustomProperty{
                                 .make =
                                     [](const coil::widgets::CustomEditing&) {
                                         return coil::foundation::makeUnexpected(
                                             coil::foundation::ErrorCode::NotFound, "nothing");
                                     },
                                 .read = {}},
                         .tooltip = {},
                         .isEnabled = {}}}}};
    EXPECT_FALSE(h.panel->setSections(broken).has_value());
    EXPECT_EQ(h.panel->childCount(), 0U);
    EXPECT_EQ(h.root.childCount(), 1U);
}

} // namespace
