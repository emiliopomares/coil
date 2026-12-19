// AssetField: what it shows, what is dragged onto it through the router, and its cross.
#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/asset_field.hpp>
#include <coil/widgets/drag_layer.hpp>
#include <coil/widgets/theme.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using coil::core::DragPayload;
using coil::core::IntentRouter;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::widgets::AssetField;

/// What the source offers: a file and whether it is a picture.
struct Asset {
    std::string name;
    bool picture = false;
};

/// Offers `offered` when dragged.
class Source final : public Widget {
public:
    explicit Source(UiContext& context)
        : Widget(context) {}

    [[nodiscard]] std::optional<DragPayload> startDrag(Point /*position*/) override {
        return DragPayload{offered.name, offered};
    }

    Asset offered;
};

/// The source at x 0 to 100, the field at 100 to 300, both 24 high.
class Row final : public Widget {
public:
    explicit Row(UiContext& context)
        : Widget(context) {}

protected:
    void arrangeContent(Rect /*area*/) override {
        for (std::size_t i = 0; i < childCount(); ++i) {
            const float left = i == 0 ? 0.0F : 100.0F;
            childAt(i).arrange({.origin = {.x = left, .y = 0.0F},
                                .size = {.width = i == 0 ? 100.0F : 200.0F, .height = 24.0F}});
        }
    }
};

struct Harness {
    UiContext context;
    coil::render::testing::FakeTextEngine engine;
    coil::widgets::Theme theme{.font = engine.addFont({})};
    Row root{context};
    Source* source = &root.addChild(std::make_unique<Source>(context));
    AssetField* field =
        &root.addChild(std::make_unique<AssetField>(context, engine, theme.detailsStyle().asset));
    IntentRouter router{context, root.handle()};
    std::vector<std::string> dropped;
    int cleared = 0;

    Harness() {
        field->setAccepts([](const DragPayload& payload) {
            const auto* const asset = payload.get<Asset>();
            return asset != nullptr && asset->picture;
        });
        field->setOnDrop([this](const DragPayload& payload) {
            dropped.push_back(payload.get<Asset>() != nullptr ? payload.get<Asset>()->name : "?");
        });
        EXPECT_TRUE(coil::layout::layoutRoot(root, {.width = 300.0F, .height = 24.0F}).has_value());
    }

    void route(const coil::core::Intent& intent) { static_cast<void>(router.route(intent)); }

    /// Presses on the source, then moves to `x` on the field without letting go.
    void dragTo(float x) {
        route(coil::core::PointerDown{
            .window = {}, .pointer = {}, .position = {.x = 50.0F, .y = 12.0F}});
        route(
            coil::core::PointerMove{.window = {}, .pointer = {}, .position = {.x = x, .y = 12.0F}});
    }

    void releaseAt(float x) {
        route(coil::core::PointerUp{.window = {}, .pointer = {}, .position = {.x = x, .y = 12.0F}});
    }

    [[nodiscard]] std::string name() const { return field->automationSnapshot().info.name; }
};

TEST(AssetField, ShowsTheNameOfWhatItRefersToOrNone) {
    const Harness h;
    EXPECT_EQ(h.name(), "None");
    EXPECT_EQ(h.field->automationSnapshot().info.description, "asset field");
    h.field->setShown("rock.png");
    EXPECT_EQ(h.name(), "rock.png");
}

TEST(AssetField, TakesWhatItAcceptsWhenItIsDroppedOnItRingedWhileOver) {
    Harness h;
    h.source->offered = {.name = "rock.png", .picture = true};
    h.dragTo(200.0F);
    EXPECT_TRUE(h.field->isAccepting());
    EXPECT_EQ(
        h.router.drag().transform([](const coil::core::ActiveDrag& drag) { return drag.target; }),
        std::optional{h.field->handle()});
    h.releaseAt(200.0F);
    EXPECT_FALSE(h.field->isAccepting());
    EXPECT_EQ(h.dropped, std::vector<std::string>{"rock.png"});
}

TEST(AssetField, RefusesWhatItDoesNotAcceptAndForgetsWhatLeavesIt) {
    Harness h;
    h.source->offered = {.name = "crate.fbx", .picture = false};
    h.dragTo(200.0F);
    EXPECT_FALSE(h.field->isAccepting());
    h.releaseAt(200.0F);
    EXPECT_TRUE(h.dropped.empty());

    h.source->offered = {.name = "rock.png", .picture = true};
    h.dragTo(200.0F);
    EXPECT_TRUE(h.field->isAccepting());
    h.route(
        coil::core::PointerMove{.window = {}, .pointer = {}, .position = {.x = 60.0F, .y = 12.0F}});
    EXPECT_FALSE(h.field->isAccepting()) << "back over the source";
    h.releaseAt(60.0F);
    EXPECT_TRUE(h.dropped.empty());
}

TEST(AssetField, ItsCrossIsThereOnlyWhenItCanClearSomething) {
    const Harness h;
    EXPECT_EQ(h.field->clearBounds(), std::nullopt) << "no onClear";
    h.field->setOnClear([] {});
    EXPECT_EQ(h.field->clearBounds(), std::nullopt) << "nothing to clear";
    h.field->setShown("rock.png");
    EXPECT_GT(h.field->clearBounds().value_or(Rect{}).left(), 250.0F) << "at the right end";
    const coil::core::AutomationNode node = h.field->automationSnapshot();
    ASSERT_EQ(node.children.size(), 1U);
    EXPECT_EQ(node.children.front().info.name, "Clear");
}

TEST(AssetField, APressOnItsCrossClearsItAndNowhereElse) {
    Harness h;
    h.field->setOnClear([&h] { ++h.cleared; });
    h.field->setShown("rock.png");
    const Rect at = h.field->clearBounds().value_or(Rect{});
    h.route(
        coil::core::PointerDown{.window = {},
                                .pointer = {},
                                .position = {.x = at.left() + (at.size.width / 2.0F), .y = 12.0F}});
    EXPECT_EQ(h.cleared, 1);
    h.route(coil::core::PointerDown{
        .window = {}, .pointer = {}, .position = {.x = 120.0F, .y = 12.0F}});
    EXPECT_EQ(h.cleared, 1) << "only the cross clears it";
}

TEST(DragLayer, ShowsNothingForAPayloadWithoutALabelWhoseSourceDrawsItsOwn) {
    Harness h;
    coil::widgets::DragLayer layer{h.context, h.engine, h.theme.dragLayerStyle()};
    ASSERT_TRUE(coil::layout::layoutRoot(layer, {.width = 300.0F, .height = 100.0F}).has_value());
    h.source->offered = {.name = "", .picture = true};
    h.dragTo(200.0F);
    ASSERT_TRUE(h.router.drag().has_value());
    layer.follow(h.router);
    EXPECT_EQ(layer.boxBounds(), std::nullopt);
    h.releaseAt(200.0F);
    h.source->offered = {.name = "rock.png", .picture = true};
    h.dragTo(200.0F);
    layer.follow(h.router);
    EXPECT_TRUE(layer.boxBounds().has_value()) << "a labelled payload shows its label";
}

} // namespace
