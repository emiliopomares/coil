#include "frame_cost.hpp"

#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/clock.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/checkbox.hpp>
#include <coil/widgets/graph_canvas.hpp>
#include <coil/widgets/item_view.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/scroll_view.hpp>
#include <coil/widgets/theme.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <ostream>
#include <ratio>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace frame_cost {

namespace {

using coil::foundation::Expected;
namespace widgets = coil::widgets;

constexpr std::size_t kPanelRows = 180;
constexpr std::size_t kColumnRows = 10'000;
constexpr std::size_t kListItems = 1'000'000;
constexpr std::uint32_t kNodes = 2'000;
constexpr std::uint32_t kWires = 3'000;
constexpr std::uint32_t kNodesPerLine = 50;
constexpr int kFrames = 15;

/// A graph to look at.
class Canvas final : public widgets::GraphCanvas {
public:
    Canvas(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
           const widgets::GraphCanvasStyle& style)
        : GraphCanvas(context, shaper, style) {}

protected:
    void moveNodes(std::span<const widgets::GraphMove> /*moves*/) override {}

    void connect(widgets::GraphPort /*outlet*/, widgets::GraphPort /*inlet*/) override {}

    void disconnect(widgets::GraphPort /*inlet*/) override {}
};

/// Makes the rows that the scenes are made of, keeping the first error.
class Rows {
public:
    Rows(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
         coil::render::FontId font)
        : m_context{&context}
        , m_shaper{&shaper}
        , m_theme{.font = font} {}

    /// "Property 12", a button and a checkbox.
    [[nodiscard]] std::unique_ptr<coil::core::Widget> make(std::size_t index) {
        auto row = widgets::makeRow(*m_context, {.spacing = m_theme.spacing});
        add(*row, widgets::Label::create(*m_context, *m_shaper, m_theme.textStyle(),
                                         std::format("Property {}", index)));
        add(*row, widgets::Button::create(*m_context, *m_shaper, m_theme.buttonStyle(), "Reset"));
        add(*row, widgets::Checkbox::create(*m_context, *m_shaper, m_theme.checkStyle(), "On"));
        return row;
    }

    [[nodiscard]] const widgets::Theme& theme() const noexcept { return m_theme; }

    [[nodiscard]] const std::optional<coil::Error>& failure() const noexcept { return m_failure; }

private:
    template <typename W>
    void add(coil::core::Widget& row, Expected<std::unique_ptr<W>> made) {
        if (made) {
            row.addChild(std::move(*made));
        } else if (!m_failure) {
            m_failure = made.error();
        }
    }

    coil::core::UiContext* m_context;
    const coil::render::TextShaper* m_shaper;
    widgets::Theme m_theme;
    std::optional<coil::Error> m_failure;
};

[[nodiscard]] widgets::Graph largeGraph() {
    widgets::Graph graph;
    graph.nodes.reserve(kNodes);
    for (std::uint32_t index = 0; index < kNodes; ++index) {
        const std::uint32_t line = index / kNodesPerLine;
        widgets::GraphNode node{
            .id = index + 1,
            .position = {.x = static_cast<float>(index % kNodesPerLine) * 220.0F,
                         .y = static_cast<float>(line) * 160.0F},
            .title = std::format("Node {}", index + 1)};
        node.inlets = {{.label = "A"}, {.label = "B"}};
        node.outlets = {{.label = "Out"}};
        graph.nodes.push_back(std::move(node));
    }
    graph.links.reserve(kWires);
    for (std::uint32_t index = 0; index < kWires; ++index) {
        // To the next node first, and then to the one below that.
        const std::uint32_t from = index % kNodes;
        const bool isBelow = index >= kNodes;
        const std::uint32_t to = (from + 1 + (isBelow ? kNodesPerLine : 0)) % kNodes;
        graph.links.push_back({.outlet = {.node = from + 1, .index = 0},
                               .inlet = {.node = to + 1, .index = isBelow ? 1U : 0U}});
    }
    return graph;
}

} // namespace

Expected<std::vector<Scene>> makeScenes(coil::core::UiContext& context,
                                        const coil::render::TextShaper& shaper,
                                        coil::render::FontId font) {
    const auto rows = std::make_shared<Rows>(context, shaper, font);
    std::vector<Scene> scenes;

    auto panel = std::make_unique<widgets::WrapPanel>(context, 24.0F, 4.0F);
    for (std::size_t index = 0; index < kPanelRows; ++index) {
        panel->addChild(rows->make(index));
    }
    scenes.push_back(
        {.name = std::format("{} rows of controls in view", kPanelRows), .root = std::move(panel)});

    auto column = widgets::makeColumn(context);
    for (std::size_t index = 0; index < kColumnRows; ++index) {
        column->addChild(rows->make(index));
    }
    auto scroll = std::make_unique<widgets::ScrollView>(context, widgets::ScrollViewStyle{});
    scroll->setContent(std::move(column));
    scenes.push_back(
        {.name = std::format("{} rows in a scroll view", kColumnRows), .root = std::move(scroll)});

    scenes.push_back(
        {.name = std::format("list of {} rows", kListItems),
         .root = std::make_unique<widgets::ListView>(
             context,
             widgets::ItemSource{.count = [] { return kListItems; },
                                 .id = {},
                                 .make = [rows](std::size_t index) { return rows->make(index); },
                                 .name = {}},
             rows->theme().rowHeight)});

    for (const bool isFar : {false, true}) {
        auto canvas = std::make_unique<Canvas>(context, shaper, rows->theme().graphCanvasStyle());
        canvas->setGraph(largeGraph());
        if (isFar) {
            if (const Expected<void> done = coil::layout::layoutRoot(*canvas, kSize); !done) {
                return std::unexpected{done.error()};
            }
            canvas->frameAll();
        }
        scenes.push_back({.name = std::format("graph of {} nodes, {}", kNodes,
                                              isFar ? "all in view" : "actual size"),
                          .root = std::move(canvas)});
    }
    if (rows->failure()) {
        return std::unexpected{*rows->failure()};
    }
    return scenes;
}

Expected<Cost> measure(coil::core::Widget& root, coil::render::RenderBackend& renderer,
                       const coil::platform::Clock& clock) {
    const Expected<coil::render::RenderTargetId> target =
        renderer.createTarget({.size = kSize, .scale = 1.0F});
    if (!target) {
        return std::unexpected{target.error()};
    }
    Expected<void> outcome;
    const auto timed = [&clock, &outcome](const auto& step) {
        const auto start = clock.now();
        if (const Expected<void> done = step(); !done && outcome) {
            outcome = done;
        }
        return std::chrono::duration<double, std::milli>(clock.now() - start).count();
    };
    std::vector<double> layouts;
    std::vector<double> paints;
    std::vector<double> draws;
    Cost cost;
    for (int frame = 0; frame < kFrames && outcome; ++frame) {
        layouts.push_back(timed([&root] { return coil::layout::layoutRoot(root, kSize); }));
        coil::render::DrawList list;
        paints.push_back(timed([&root, &list] -> Expected<void> {
            root.paintTree(list);
            return {};
        }));
        cost.commands = list.commands().size();
        draws.push_back(timed([&] -> Expected<void> {
            Expected<void> drawn = renderer.submit(*target, list);
            if (drawn) {
                drawn = renderer.present(*target);
            }
            // Reading a pixel back waits for a GPU to finish.
            const bool isRead =
                renderer
                    .capture(*target,
                             coil::foundation::Rect{.origin = {},
                                                    .size = {.width = 1.0F, .height = 1.0F}})
                    .isReady();
            return isRead ? drawn
                          : coil::foundation::makeUnexpected(
                                coil::foundation::ErrorCode::Unavailable, "no capture at once");
        }));
    }
    const Expected<void> destroyed = renderer.destroyTarget(*target);
    if (!outcome || !destroyed) {
        return std::unexpected{outcome ? destroyed.error() : outcome.error()};
    }
    const auto median = [](std::vector<double>& times) {
        std::ranges::sort(times);
        return times.at(times.size() / 2);
    };
    cost.layout = median(layouts);
    cost.paint = median(paints);
    cost.draw = median(draws);
    return cost;
}

Expected<void> report(std::ostream& out, std::string_view title, const std::vector<Scene>& scenes,
                      coil::render::RenderBackend& renderer, const coil::platform::Clock& clock) {
    out << std::format("{:<38}{:>9}{:>9}{:>9}{:>10}\n", title, "layout", "paint", "draw",
                       "commands");
    for (const Scene& scene : scenes) {
        const Expected<Cost> cost = measure(*scene.root, renderer, clock);
        if (!cost) {
            return std::unexpected{cost.error()};
        }
        out << std::format("  {:<36}{:>9.2f}{:>9.2f}{:>9.2f}{:>10}\n", scene.name, cost->layout,
                           cost->paint, cost->draw, cost->commands);
    }
    return {};
}

} // namespace frame_cost
