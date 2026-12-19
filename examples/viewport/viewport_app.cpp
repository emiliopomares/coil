#include "viewport_app.hpp"

#include "box_select.hpp"
#include "camera_controller.hpp"
#include "console_view.hpp"
#include "content_browser.hpp"
#include "content_icons.hpp"
#include "content_model.hpp"
#include "event_log.hpp"
#include "node_canvas.hpp"
#include "node_graph.hpp"
#include "node_palette.hpp"
#include "orbit_camera.hpp"
#include "scene_details.hpp"
#include "scene_history.hpp"
#include "scene_icons.hpp"
#include "scene_outline.hpp"
#include "view_toolbar.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/undo_history.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/docking/dock_model.hpp>
#include <coil/docking/dock_space.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/actions.hpp>
#include <coil/widgets/alert_dialog.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/color_model.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/drag_layer.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/scroll_view.hpp>
#include <coil/widgets/search_box.hpp>
#include <coil/widgets/splitter.hpp>
#include <coil/widgets/theme.hpp>
#include <coil/widgets/transform_gizmo.hpp>
#include <coil/widgets/tree_view.hpp>
#include <coil/widgets/viewport.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace viewport_demo {

namespace {

using coil::foundation::Expected;
using coil::foundation::Insets;
using coil::render::Color;

constexpr Color kPanel = Color::fromHex(0x1E1E24FFU);
constexpr Color kStatusBar = Color::fromHex(0x17171CFFU);
constexpr Color kText = Color::fromHex(0xE8E8ECFFU);
constexpr Color kDimText = Color::fromHex(0x9A9AA6FFU);
constexpr Color kViewportFill = Color::fromHex(0x101014FFU);
constexpr float kMargin = 12.0F;
constexpr float kLine = 22.0F;
constexpr Color kRowText = Color::fromHex(0xD0D0D8FFU);
/// Where the outliner's search box starts: below its heading and the "Reset view" button.
constexpr float kSearchTop = kMargin + kLine + 42.0F;
constexpr float kTreeTop = kSearchTop + 32.0F;

void writeToStderr(std::string_view text) noexcept {
    // A failed write to stderr cannot be reported anywhere, so its result is deliberately unused.
    static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
}

/// Prints "viewport: <Code>[: <message>]" to stderr. Cannot throw.
void reportError(const coil::Error& error) noexcept {
    writeToStderr("viewport: ");
    writeToStderr(coil::foundation::toString(error.code()));
    if (!error.message().empty()) {
        writeToStderr(": ");
        writeToStderr(error.message());
    }
    writeToStderr("\n");
}

[[nodiscard]] float degrees(float radians) noexcept {
    return radians * 180.0F / std::numbers::pi_v<float>;
}

/// A pane filled with one colour; its children are stacked over it.
class Panel final : public coil::core::Widget {
public:
    Panel(coil::core::UiContext& context, Color fill)
        : Widget(context)
        , m_fill{fill} {}

protected:
    void paint(coil::render::Painter& painter) const override {
        painter.fillRect(bounds(), m_fill);
    }

private:
    Color m_fill;
};

/// A widget that draws nothing and stacks its children: the root, so overlays (the drag ghost, an
/// alert) can sit above the editor.
class Stack final : public coil::core::Widget {
public:
    explicit Stack(coil::core::UiContext& context)
        : Widget(context) {}
};

/// Work deferred until the current input batch is over (see Defer).
using DeferredWork = std::vector<std::function<void()>>;

/// One OS window of the app: its renderer and its UiWindow, which owns the tree under `root`.
/// Members go in reverse order: the UiWindow (and its render target) before the renderer.
struct DemoWindow {
    coil::platform::WindowId id;
    std::unique_ptr<WindowRendering> rendering;
    std::unique_ptr<coil::core::UiWindow> ui;
    Stack* root = nullptr; ///< Owned by ui.

    /// Makes the window's renderer current and renders a frame.
    [[nodiscard]] Expected<void> render() const {
        if (Expected<void> current = rendering->makeCurrent(); !current) {
            return current;
        }
        return ui->renderFrame();
    }
};

/// The windows tabs were torn off into (SPEC-0053): each has its own renderer from the factory and
/// a stacking root holding the tab stack's view. Closing waits for the current input batch to end.
class TornOffWindows final : public coil::docking::FloatingWindows {
public:
    /// Called on a new window once its UiWindow exists, e.g. to set its after-layout work.
    using Prepare = std::function<void(DemoWindow&)>;
    /// Called before a window goes, with its renderer current, e.g. to destroy its surfaces.
    using BeforeClose = std::function<Expected<void>(DemoWindow&)>;

    TornOffWindows(coil::core::UiContext& context, coil::platform::WindowSystem& windows,
                   const RenderingFactory& factory, Defer defer, ReportError reportError)
        : m_context{&context}
        , m_windows{&windows}
        , m_factory{&factory}
        , m_defer{std::move(defer)}
        , m_reportError{std::move(reportError)} {}

    TornOffWindows(const TornOffWindows&) = delete;
    TornOffWindows& operator=(const TornOffWindows&) = delete;
    TornOffWindows(TornOffWindows&&) = delete;
    TornOffWindows& operator=(TornOffWindows&&) = delete;
    ~TornOffWindows() override = default;

    void setHooks(Prepare prepare, BeforeClose beforeClose) {
        m_prepare = std::move(prepare);
        m_beforeClose = std::move(beforeClose);
    }

    [[nodiscard]] Expected<coil::platform::WindowId>
    open(coil::docking::ScreenRect rect, std::unique_ptr<coil::core::Widget> view) override {
        const Expected<coil::platform::WindowId> id =
            m_windows->createWindow({.title = std::string{kFloatingTitle},
                                     .size = rect.size,
                                     .resizable = true,
                                     .position = rect.origin});
        if (!id) {
            return id;
        }
        auto window = std::make_unique<DemoWindow>();
        window->id = *id;
        Expected<void> made = attach(*window, std::move(view));
        if (!made) {
            window->ui.reset();
            window->rendering.reset();
            if (const Expected<void> destroyed = m_windows->destroyWindow(*id); !destroyed) {
                m_reportError(destroyed.error()); // the first error is returned
            }
            return std::unexpected{made.error()};
        }
        if (m_prepare) {
            m_prepare(*window);
        }
        m_open.push_back(std::move(window));
        return id;
    }

    [[nodiscard]] Expected<void> close(coil::platform::WindowId window) override {
        if (find(window) == nullptr) {
            return coil::foundation::makeUnexpected(
                coil::ErrorCode::NotFound, std::format("no torn-off window {}", window.value));
        }
        m_defer([this, window] {
            if (Expected<void> closed = destroy(window); !closed) {
                m_reportError(closed.error());
            }
        });
        return {};
    }

    /// Closes every window now, e.g. when the app ends. Returns the first error.
    [[nodiscard]] Expected<void> closeAll() {
        Expected<void> result;
        while (!m_open.empty()) {
            if (Expected<void> closed = destroy(m_open.back()->id); !closed && result) {
                result = std::move(closed);
            }
        }
        return result;
    }

    [[nodiscard]] std::size_t count() const noexcept { return m_open.size(); }

    [[nodiscard]] DemoWindow& at(std::size_t index) const { return *m_open.at(index); }

    /// The open window `id`, or nullptr.
    [[nodiscard]] DemoWindow* find(coil::platform::WindowId id) const {
        const auto found = std::ranges::find_if(
            m_open, [id](const std::unique_ptr<DemoWindow>& each) { return each->id == id; });
        return found == m_open.end() ? nullptr : found->get();
    }

private:
    /// Gives `window` a renderer and a UiWindow showing `view`.
    [[nodiscard]] Expected<void> attach(DemoWindow& window,
                                        std::unique_ptr<coil::core::Widget> view) {
        Expected<std::unique_ptr<WindowRendering>> rendering = (*m_factory)(window.id);
        if (!rendering) {
            return std::unexpected{rendering.error()};
        }
        window.rendering = std::move(*rendering);
        if (Expected<void> current = window.rendering->makeCurrent(); !current) {
            return current;
        }
        auto root = std::make_unique<Stack>(*m_context);
        window.root = root.get();
        root->addChild(std::move(view));
        Expected<std::unique_ptr<coil::core::UiWindow>> ui = coil::core::UiWindow::create(
            *m_context, *m_windows, window.rendering->renderer(), window.id, std::move(root),
            window.rendering->presentation());
        if (!ui) {
            return std::unexpected{ui.error()};
        }
        window.ui = std::move(*ui);
        return {};
    }

    /// Runs the before-close work, then destroys the window, its tree and its renderer.
    [[nodiscard]] Expected<void> destroy(coil::platform::WindowId id) {
        const auto found = std::ranges::find_if(
            m_open, [id](const std::unique_ptr<DemoWindow>& each) { return each->id == id; });
        if (found == m_open.end()) {
            return {}; // already gone
        }
        std::unique_ptr<DemoWindow> window = std::move(*found);
        m_open.erase(found);
        Expected<void> result = window->rendering->makeCurrent();
        if (result && m_beforeClose) {
            result = m_beforeClose(*window);
        }
        window->ui.reset();
        window->rendering.reset();
        if (const Expected<void> destroyed = m_windows->destroyWindow(id); !destroyed && result) {
            result = destroyed;
        }
        return result;
    }

    coil::core::UiContext* m_context;
    coil::platform::WindowSystem* m_windows;
    const RenderingFactory* m_factory;
    Defer m_defer;
    ReportError m_reportError;
    Prepare m_prepare;
    BeforeClose m_beforeClose;
    std::vector<std::unique_ptr<DemoWindow>> m_open;
};

/// The loop body: logs every window event and input event, quits when the main window is asked to
/// close (a torn-off one goes to `onClose`), hands window events and input to every window, runs
/// the work deferred meanwhile, and when a frame is due runs `beforeFrame` and renders every
/// window; then waits as long as the scheduler allows. Ends with `failure` once set.
class Loop final : public coil::platform::AppDelegate {
public:
    using OnClose = std::function<void(coil::platform::WindowId)>;
    using BeforeFrame = std::function<Expected<void>()>;

    struct Parts {
        coil::platform::InputSource* input;
        coil::platform::FrameScheduler* scheduler;
        const DemoWindow* main;
        const TornOffWindows* torn;
        DeferredWork* deferred;
        EventLog* log;
        const std::optional<coil::Error>* failure;
        coil::widgets::DragLayer* drag; ///< The main window's.
        OnClose onClose;
        BeforeFrame beforeFrame;
        /// Runs the shortcuts of keys no widget used.
        const coil::widgets::ActionSet* shortcuts;
    };

    explicit Loop(Parts parts)
        : m_parts{std::move(parts)} {}

    [[nodiscard]] Expected<coil::platform::IterationResult>
    iterate(std::span<const coil::platform::WindowEvent> events) override {
        for (const coil::platform::WindowEvent& event : events) {
            m_parts.log->add(describe(event));
            if (const auto* close = std::get_if<coil::platform::CloseRequested>(&event)) {
                if (close->window == m_parts.main->id) {
                    return coil::platform::IterationResult{.wait = std::nullopt, .quit = true};
                }
                m_parts.onClose(close->window);
                continue;
            }
            visitWindows(
                [&event](const DemoWindow& window) { window.ui->handleWindowEvent(event); });
        }
        for (const coil::platform::RawInputEvent& raw : m_parts.input->pollInput()) {
            m_parts.log->add(describe(raw), mergeKey(raw));
            bool used = false;
            visitWindows([&raw, &used](const DemoWindow& window) {
                used = window.ui->offerInput(raw) || used;
            });
            if (const auto* press = std::get_if<coil::platform::KeyPressed>(&raw);
                press != nullptr && !used) {
                static_cast<void>(m_parts.shortcuts->run(*press));
            }
        }
        m_parts.drag->follow(m_parts.main->ui->router());
        // In order; work deferred by this work waits for the next iteration.
        for (const std::function<void()>& work : std::exchange(*m_parts.deferred, {})) {
            work();
        }
        if (m_parts.failure->has_value()) {
            return std::unexpected{**m_parts.failure};
        }
        if (m_parts.scheduler->frameDue()) {
            if (Expected<void> ready = m_parts.beforeFrame(); !ready) {
                return std::unexpected{ready.error()};
            }
            if (Expected<void> rendered =
                    forEachWindow([](const DemoWindow& window) { return window.render(); });
                !rendered) {
                return std::unexpected{rendered.error()};
            }
        }
        return coil::platform::IterationResult{.wait = m_parts.scheduler->waitBudget(),
                                               .quit = false};
    }

private:
    /// Runs `visit` on the main window, then on each torn-off one (counted again each time, as
    /// input may open one).
    template <typename Visit>
    void visitWindows(const Visit& visit) const {
        visit(*m_parts.main);
        for (std::size_t i = 0; i < m_parts.torn->count(); ++i) {
            visit(m_parts.torn->at(i));
        }
    }

    /// Runs `work` on the main window, then on each torn-off one (counted again each time, as
    /// input may open one); stops at the first error.
    template <typename Work>
    [[nodiscard]] Expected<void> forEachWindow(const Work& work) const {
        if (Expected<void> done = work(*m_parts.main); !done) {
            return done;
        }
        for (std::size_t i = 0; i < m_parts.torn->count(); ++i) {
            if (Expected<void> done = work(m_parts.torn->at(i)); !done) {
                return done;
            }
        }
        return {};
    }

    Parts m_parts;
};

/// A label placed `top` DIPs below its pane's top edge, kMargin from its left edge.
Expected<std::unique_ptr<coil::widgets::Label>> placedLabel(coil::core::UiContext& context,
                                                            const coil::render::TextShaper& shaper,
                                                            const coil::widgets::TextStyle& style,
                                                            std::string text, float top) {
    Expected<std::unique_ptr<coil::widgets::Label>> label =
        coil::widgets::Label::create(context, shaper, style, std::move(text));
    if (!label) {
        return label;
    }
    if (Expected<void> placed = (*label)->setModifiers(
            coil::layout::ModifierChain{}
                .then(coil::layout::padding(Insets{.left = kMargin, .top = top}))
                .then(coil::layout::align(coil::layout::Alignment::topStart())));
        !placed) {
        return std::unexpected{placed.error()};
    }
    return label;
}

/// The widgets the app talks to.
struct Editor {
    coil::widgets::Viewport* viewport = nullptr;
    coil::widgets::Label* status = nullptr;
    coil::widgets::Button* reset = nullptr;
    coil::widgets::TreeView* outliner = nullptr;
    coil::widgets::ScrollView* detailsView = nullptr; ///< Empty until there is a window tree.
    coil::widgets::DetailsPanel* details = nullptr;
    SceneIcons* icons = nullptr;
    ViewToolbar* toolbar = nullptr;
    coil::widgets::TransformGizmo* gizmo = nullptr;
};

/// The outliner: a heading, the "Reset view" button, a box to search in the names, then the scene's
/// objects as a tree that fills the rest. The button comes first in the tree of widgets, so Tab
/// reaches it first.
Expected<std::unique_ptr<Panel>>
buildOutliner(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
              coil::render::FontId font, const std::vector<SceneObject>& scene, Editor& editor) {
    const coil::widgets::TextStyle heading{.font = font, .size = kFontSize, .color = kText};
    auto panel = std::make_unique<Panel>(context, kPanel);
    Expected<std::unique_ptr<coil::widgets::Label>> title =
        placedLabel(context, shaper, heading, "Outliner", kMargin);
    if (!title) {
        return std::unexpected{title.error()};
    }
    panel->addChild(std::move(*title));
    Expected<std::unique_ptr<coil::widgets::Button>> reset = coil::widgets::Button::create(
        context, shaper, coil::widgets::ButtonStyle{.text = heading}, "Reset view");
    if (!reset) {
        return std::unexpected{reset.error()};
    }
    if (Expected<void> placed = (*reset)->setModifiers(
            coil::layout::ModifierChain{}
                .then(coil::layout::padding(Insets{.left = kMargin, .top = kMargin + kLine}))
                .then(coil::layout::align(coil::layout::Alignment::topStart())));
        !placed) {
        return std::unexpected{placed.error()};
    }
    editor.reset = &panel->addChild(std::move(*reset));
    std::unique_ptr<coil::widgets::TreeView> tree = coil::widgets::TreeView::create(
        context, shaper,
        coil::widgets::TreeViewStyle{.text = {.font = font, .size = kFontSize, .color = kRowText}},
        coil::widgets::SelectionMode::Multiple);
    if (Expected<void> filled = tree->setItems(outlineOf(scene)); !filled) {
        return std::unexpected{filled.error()};
    }
    tree->setExpanded(scene.front().id, true);
    if (Expected<void> placed = tree->setModifiers(coil::layout::ModifierChain{}.then(
            coil::layout::padding(Insets{.left = 4.0F, .top = kTreeTop, .right = 4.0F})));
        !placed) {
        return std::unexpected{placed.error()};
    }
    const coil::widgets::Theme theme{.font = font};
    Expected<std::unique_ptr<coil::widgets::SearchBox>> search = coil::widgets::SearchBox::create(
        context, shaper, nullptr, theme.textFieldStyle(), "Search");
    if (!search) {
        return std::unexpected{search.error()};
    }
    // A column, to be as wide as the panel; it lets the pointer through below the box.
    auto column = coil::widgets::makeColumn(
        context, {.crossAxis = coil::layout::CrossAxisAlignment::Stretch});
    if (Expected<void> placed = column->setModifiers(coil::layout::ModifierChain{}.then(
            coil::layout::padding(Insets{.left = kMargin, .top = kSearchTop, .right = kMargin})));
        !placed) {
        return std::unexpected{placed.error()};
    }
    (*search)->setOnChange([shown = tree.get()](const std::string& query) {
        shown->setFilter(query.empty() ? nullptr
                                       : std::function{[query = query](const std::string& name) {
                                             return coil::widgets::matchesSearch(name, query);
                                         }});
    });
    column->addChild(std::move(*search));
    panel->addChild(std::move(column));
    editor.outliner = &panel->addChild(std::move(tree));
    return panel;
}

/// The status bar: the camera line and a line of help.
Expected<std::unique_ptr<Panel>> buildStatusBar(coil::core::UiContext& context,
                                                const coil::render::TextShaper& shaper,
                                                coil::render::FontId font, Editor& editor) {
    auto panel = std::make_unique<Panel>(context, kStatusBar);
    Expected<std::unique_ptr<coil::widgets::Label>> status =
        placedLabel(context, shaper, {.font = font, .size = kFontSize, .color = kText},
                    cameraText(homeCamera()), kMargin);
    if (!status) {
        return std::unexpected{status.error()};
    }
    editor.status = &panel->addChild(std::move(*status));
    Expected<std::unique_ptr<coil::widgets::Label>> help =
        placedLabel(context, shaper, {.font = font, .size = kFontSize, .color = kDimText},
                    "Drag: orbit    Right-drag or Shift+drag: pan    Scroll: zoom to pointer    "
                    "Drop a card from "
                    "the content browser on the view",
                    kMargin + kLine);
    if (!help) {
        return std::unexpected{help.error()};
    }
    panel->addChild(std::move(*help));
    return panel;
}

/// The node editor: its canvas | the palette feeding it, split by a draggable divider. `made` is
/// set to the canvas.
Expected<std::unique_ptr<coil::core::Widget>>
buildNodeEditor(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                coil::render::FontId font, GraphReport report, NodeCanvas*& made) {
    auto canvas = std::make_unique<NodeCanvas>(context, shaper, font, kFontSize, std::move(report));
    made = canvas.get();
    Expected<std::unique_ptr<NodePalette>> palette =
        NodePalette::create(context, shaper, font, kFontSize, *canvas);
    if (!palette) {
        return std::unexpected{palette.error()};
    }
    std::unique_ptr<coil::widgets::Splitter> split = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Horizontal, std::move(canvas), std::move(*palette));
    split->setFraction(kNodeCanvasFraction);
    split->setMinimums({.first = kMinView, .second = kMinPanel});
    return split;
}

/// Adds handles over `viewport` that see the world as `controller`'s camera does.
coil::widgets::TransformGizmo& addGizmo(coil::core::UiContext& context,
                                        coil::widgets::Viewport& viewport,
                                        const CameraController& controller) {
    auto& gizmo = viewport.addChild(std::make_unique<coil::widgets::TransformGizmo>(context));
    gizmo.setProjection([&controller, view = &viewport](coil::widgets::Vector3 point)
                            -> std::optional<coil::foundation::Point> {
        const coil::foundation::Rect area = view->contentBounds();
        const std::optional<coil::foundation::Point> local =
            controller.camera().project(Vec3{.x = point.x, .y = point.y, .z = point.z}, area.size);
        if (!local) {
            return std::nullopt;
        }
        return coil::foundation::Point{.x = area.left() + local->x, .y = area.top() + local->y};
    });
    return gizmo;
}

/// The selected objects of `scene` that have a place (and so handles).
std::vector<SceneObject*> placedSelection(const Editor& editor, std::vector<SceneObject>& scene) {
    std::vector<SceneObject*> placed;
    for (const coil::widgets::TreeItemId id : editor.outliner->selection().ids()) {
        SceneObject* const object = findObject(scene, id);
        if (object != nullptr && object->position) {
            placed.push_back(object);
        }
    }
    return placed;
}

/// Puts the handles in the middle of the selected objects that have a place, or hides them if
/// none has.
void aimGizmo(const Editor& editor, std::vector<SceneObject>& scene) {
    const std::vector<SceneObject*> placed = placedSelection(editor, scene);
    if (placed.empty()) {
        editor.gizmo->setTarget(std::nullopt);
        return;
    }
    Vec3 sum{};
    for (const SceneObject* object : placed) {
        const Vec3 at = object->position.value_or(Vec3{});
        sum = Vec3{.x = sum.x + at.x, .y = sum.y + at.y, .z = sum.z + at.z};
    }
    const auto count = static_cast<float>(placed.size());
    editor.gizmo->setTarget(
        coil::widgets::Vector3{.x = sum.x / count, .y = sum.y / count, .z = sum.z / count});
}

/// `value` with its `axis` component set to `to`.
Vec3 withAxis(Vec3 value, coil::widgets::GizmoAxis axis, float to) {
    switch (axis) {
    case coil::widgets::GizmoAxis::X:
        value.x = to;
        break;
    case coil::widgets::GizmoAxis::Y:
        value.y = to;
        break;
    case coil::widgets::GizmoAxis::Z:
        value.z = to;
        break;
    }
    return value;
}

/// `value`'s `axis` component.
float axisOf(Vec3 value, coil::widgets::GizmoAxis axis) {
    switch (axis) {
    case coil::widgets::GizmoAxis::X:
        return value.x;
    case coil::widgets::GizmoAxis::Y:
        return value.y;
    case coil::widgets::GizmoAxis::Z:
        return value.z;
    }
    return 0.0F;
}

/// `start` changed by `edit`: moved along, turned about or scaled on its axis.
SceneObject edited(const SceneObject& start, const coil::widgets::GizmoEdit& edit) {
    using coil::widgets::GizmoMode;
    SceneObject object = start;
    const Vec3 position = start.position.value_or(Vec3{});
    switch (edit.mode) {
    case GizmoMode::Move:
        if (edit.axis) {
            object.position =
                withAxis(position, *edit.axis, axisOf(position, *edit.axis) + edit.amount);
        }
        break;
    case GizmoMode::Rotate:
        if (edit.axis) {
            const float degrees = edit.amount * 180.0F / std::numbers::pi_v<float>;
            object.rotation =
                withAxis(start.rotation, *edit.axis, axisOf(start.rotation, *edit.axis) + degrees);
        }
        break;
    case GizmoMode::Scale:
        object.scale = edit.axis ? withAxis(start.scale, *edit.axis,
                                            axisOf(start.scale, *edit.axis) * edit.amount)
                                 : Vec3{.x = start.scale.x * edit.amount,
                                        .y = start.scale.y * edit.amount,
                                        .z = start.scale.z * edit.amount};
        break;
    }
    return object;
}

/// Lets the handles move, turn and scale the selected objects as they are dragged, the details
/// following: all of them move by the same amount, and each turns and scales about its own place. A
/// drag is one undo step ("Move", "Rotate" or "Scale"), logged as "viewport: moved Sun" or
/// "viewport: moved 3 objects", and Escape puts the objects back as they were.
void connectGizmo(const Editor& editor, std::vector<SceneObject>& scene, SceneHistory& history,
                  EventLog& log) {
    struct Drag {
        std::vector<SceneObject> before;
        std::vector<SceneObject> starts;
        coil::widgets::GizmoMode mode = coil::widgets::GizmoMode::Move;
    };

    const auto drag = std::make_shared<std::optional<Drag>>();
    const auto refresh = [&editor, &scene] {
        editor.icons->invalidate();
        editor.details->refresh();
        aimGizmo(editor, scene);
    };
    editor.gizmo->setOnBegin([&editor, &scene, drag](coil::widgets::GizmoMode mode,
                                                     std::optional<coil::widgets::GizmoAxis>) {
        std::vector<SceneObject> starts;
        for (const SceneObject* object : placedSelection(editor, scene)) {
            starts.push_back(*object);
        }
        if (!starts.empty()) {
            *drag = Drag{.before = scene, .starts = std::move(starts), .mode = mode};
        }
    });
    editor.gizmo->setOnChange([&scene, drag, refresh](const coil::widgets::GizmoEdit& edit) {
        if (!drag->has_value()) {
            return;
        }
        for (const SceneObject& start : (*drag)->starts) {
            if (SceneObject* const object = findObject(scene, start.id)) {
                *object = edited(start, edit);
            }
        }
        refresh();
    });
    editor.gizmo->setOnEnd([&scene, &history, &log, drag, refresh](bool stands) {
        if (!drag->has_value()) {
            return;
        }
        Drag done = std::move(**drag);
        *drag = std::nullopt;
        static constexpr std::array kLabels{"Move", "Rotate", "Scale"};
        static constexpr std::array kVerbs{"moved", "turned", "scaled"};
        const auto mode = static_cast<std::size_t>(done.mode);
        if (stands) {
            const bool changed = scene != done.before;
            history.recordSince(kLabels.at(mode), std::move(done.before));
            if (changed) {
                log.add(done.starts.size() == 1 ? std::format("viewport: {} {}", kVerbs.at(mode),
                                                              done.starts.front().name)
                                                : std::format("viewport: {} {} objects",
                                                              kVerbs.at(mode), done.starts.size()));
            }
        } else {
            scene = std::move(done.before);
            refresh();
        }
    });
}

/// W, E and R pick the handles that move, turn and scale, as in other editors.
void addToolActions(coil::widgets::ActionSet& actions, coil::widgets::TransformGizmo& gizmo,
                    EventLog& log) {
    using coil::platform::Key;
    using coil::widgets::GizmoMode;
    const std::array tools{std::tuple{Key::W, GizmoMode::Move, "move"},
                           std::tuple{Key::E, GizmoMode::Rotate, "rotate"},
                           std::tuple{Key::R, GizmoMode::Scale, "scale"}};
    std::uint32_t id = 10;
    for (const auto& [key, mode, name] : tools) {
        actions.add({.id = {.value = id++},
                     .label = std::format("{} tool", name),
                     .shortcut = coil::platform::Shortcut{.key = key, .modifiers = {}},
                     .alternates = {},
                     .run =
                         [&gizmo, &log, mode, name] {
                             gizmo.setMode(mode);
                             log.add(std::format("viewport: {} tool", name));
                         },
                     .isEnabled = {},
                     .isChecked = [&gizmo, mode] { return gizmo.mode() == mode; }});
    }
}

/// Undo (Cmd/Ctrl+Z) and Redo (Cmd/Ctrl+Shift+Z, or Ctrl+Y) of the scene's changes, logging
/// "undo: Rename" and "redo: Rename".
void addUndoActions(coil::widgets::ActionSet& actions, SceneHistory& history, EventLog& log) {
    using coil::platform::Key;
    using coil::platform::Shortcut;
    const coil::platform::KeyModifiers command = coil::platform::commandModifier();
    coil::platform::KeyModifiers shifted = command;
    shifted.shift = true;
    const auto step = [&history, &log](bool back) {
        coil::core::UndoHistory& steps = history.history();
        const std::string label{(back ? steps.undoLabel() : steps.redoLabel()).value_or("")};
        if (back ? steps.undo() : steps.redo()) {
            log.add(std::format("{}: {}", back ? "undo" : "redo", label));
        }
    };
    actions.add({.id = {.value = 1},
                 .label = "Undo",
                 .shortcut = Shortcut{.key = Key::Z, .modifiers = command},
                 .alternates = {},
                 .run = [step] { step(true); },
                 .isEnabled = [&history] { return history.history().canUndo(); },
                 .isChecked = {}});
    actions.add({.id = {.value = 2},
                 .label = "Redo",
                 .shortcut = Shortcut{.key = Key::Z, .modifiers = shifted},
                 .alternates = {Shortcut{.key = Key::Y, .modifiers = {.control = true}}},
                 .run = [step] { step(false); },
                 .isEnabled = [&history] { return history.history().canRedo(); },
                 .isChecked = {}});
}

/// Gives the scene's object `id` another name and shows it in `tree`, logging "<who>: renamed Sun
/// to Moon". Nothing for the name it has, or one that the font cannot show.
void renameInScene(coil::widgets::TreeView& tree, std::vector<SceneObject>& scene, EventLog& log,
                   std::string_view who, coil::widgets::TreeItemId id, const std::string& name) {
    const SceneObject* const object = findObject(scene, id);
    if (object == nullptr || object->name == name) {
        return;
    }
    const std::string old = object->name;
    renameObject(scene, id, name);
    if (const Expected<void> shown = tree.setItems(outlineOf(scene)); !shown) {
        renameObject(scene, id, old);
        return;
    }
    log.add(std::format("{}: renamed {} to {}", who, old, name));
}

/// Sets `axis` (0 X, 1 Y, 2 Z) of `object`'s position, rotation or scale to `value`. An object
/// without a position gets none.
void setAxisOf(SceneObject& object, TransformPart part, std::size_t axis, float value) {
    const auto set = [axis, value](Vec3& vector) {
        const std::array<float*, 3> axes{&vector.x, &vector.y, &vector.z};
        *axes.at(axis) = value;
    };
    switch (part) {
    case TransformPart::Position:
        if (object.position) {
            set(*object.position);
        }
        break;
    case TransformPart::Rotation:
        set(object.rotation);
        break;
    case TransformPart::Scale:
        set(object.scale);
        break;
    }
}

/// One axis of a transform, set to a value.
struct AxisValue {
    TransformPart part = TransformPart::Position;
    std::size_t axis = 0;
    float value = 0.0F;
};

/// Sets `to` on each of `ids` in `scene`, as one step of `history` ("Move", "Rotate" or "Scale")
/// that the steps of a drag join.
void setAxisOfAll(std::vector<SceneObject>& scene, SceneHistory& history,
                  const std::vector<coil::widgets::TreeItemId>& ids, AxisValue to) {
    static constexpr std::array kLabels{"Move", "Rotate", "Scale"};
    const auto index = static_cast<std::size_t>(to.part);
    std::string key = std::format("{} {}", kLabels.at(index), to.axis);
    for (const coil::widgets::TreeItemId id : ids) {
        key += std::format(" {}", id.value);
    }
    history.change(
        kLabels.at(index),
        [&] {
            for (const coil::widgets::TreeItemId id : ids) {
                if (SceneObject* const object = findObject(scene, id)) {
                    setAxisOf(*object, to.part, to.axis, to.value);
                }
            }
        },
        key);
}

/// What the details panel does to `scene`: each edit is a step of `history`, and the scene's icons
/// follow; setting a mesh's model or texture logs "details: Water's texture is logo.png" or
/// "details: Water has no texture".
SceneEdits sceneEdits(const Editor& editor, std::vector<SceneObject>& scene, SceneHistory& history,
                      EventLog& log) {
    return SceneEdits{
        .rename =
            [tree = editor.outliner, &scene, &history, &log](coil::widgets::TreeItemId id,
                                                             const std::string& name) {
                history.change("Rename",
                               [&] { renameInScene(*tree, scene, log, "details", id, name); });
            },
        .move =
            [icons = editor.icons, &scene, &history](coil::widgets::TreeItemId id, Vec3 position) {
                history.change(
                    "Move",
                    [&] {
                        placeObject(scene, id, position);
                        icons->invalidate();
                    },
                    std::format("move {}", id.value));
            },
        .turn =
            [icons = editor.icons, &scene, &history](coil::widgets::TreeItemId id, Vec3 degrees) {
                history.change(
                    "Rotate",
                    [&] {
                        if (SceneObject* const object = findObject(scene, id)) {
                            object->rotation = degrees;
                        }
                        icons->invalidate();
                    },
                    std::format("turn {}", id.value));
            },
        .resize =
            [icons = editor.icons, &scene, &history](coil::widgets::TreeItemId id, Vec3 scale) {
                history.change(
                    "Scale",
                    [&] {
                        if (SceneObject* const object = findObject(scene, id)) {
                            object->scale = scale;
                        }
                        icons->invalidate();
                    },
                    std::format("scale {}", id.value));
            },
        .recolor =
            [icons = editor.icons, &scene, &history](coil::widgets::TreeItemId id, Color color) {
                history.change(
                    "Change colour",
                    [&] {
                        colorObject(scene, id, color);
                        icons->invalidate();
                    },
                    std::format("colour {}", id.value));
            },
        .assign =
            [&scene, &history, &log](coil::widgets::TreeItemId id, AssetSlot slot,
                                     const std::string& file) {
                const bool mesh = slot == AssetSlot::Mesh;
                history.change(mesh ? "Set mesh" : "Set texture", [&] {
                    if (SceneObject* const object = findObject(scene, id)) {
                        (mesh ? object->mesh : object->texture) = file;
                    }
                });
                if (const SceneObject* const object = findObject(scene, id)) {
                    const std::string_view what = mesh ? "mesh" : "texture";
                    log.add(file.empty()
                                ? std::format("details: {} has no {}", object->name, what)
                                : std::format("details: {}'s {} is {}", object->name, what, file));
                }
            },
        .setAxis =
            [icons = editor.icons, &scene,
             &history](const std::vector<coil::widgets::TreeItemId>& ids, TransformPart part,
                       std::size_t axis, float value) {
                setAxisOfAll(scene, history, ids, {.part = part, .axis = axis, .value = value});
                icons->invalidate();
            }};
}

/// Fills the space under the outliner with the details of the selected object, whose name and
/// position can be changed there, and the colour of a light: "details: renamed Sun to Moon",
/// "details: Sun shines in #FFCC88", "details: Sun is at (2.00, 5.00,
/// -3.00)". Returns what shows the details of another object, or of none; it does so after the
/// current input batch.
std::function<void(std::optional<coil::widgets::TreeItemId>)>
connectDetails(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
               coil::render::FontId font, coil::core::Widget& popups, Editor& editor,
               std::vector<SceneObject>& scene, SceneHistory& history, EventLog& log, Defer defer,
               ReportError reportError) {
    const coil::widgets::Theme theme{.font = font};
    coil::widgets::DetailsStyle style = theme.detailsStyle();
    style.nameShare = 0.22F; // The pane is narrow, and a position has three numbers.
    coil::widgets::DetailsPanel* const details = &editor.detailsView->setContent(
        std::make_unique<coil::widgets::DetailsPanel>(context, shaper, nullptr, popups, style));
    editor.details = details;
    const SceneEdits edits = sceneEdits(editor, scene, history, log);
    details->setOnCommit(
        [tree = editor.outliner, &scene, &history, &log](const std::string& property) {
            history.history().seal(); // The next edit of this property is a step of its own.
            if (const std::size_t count = tree->selection().ids().size(); count > 1) {
                log.add(std::format("details: {} of {} objects set", property, count));
                return;
            }
            const std::optional<coil::widgets::TreeItemId> id = tree->selected();
            const SceneObject* const object = id ? findObject(scene, *id) : nullptr;
            if (property == "Position" && object != nullptr) {
                const Vec3 at = object->position.value_or(Vec3{});
                log.add(std::format("details: {} is at ({:.2f}, {:.2f}, {:.2f})", object->name,
                                    at.x, at.y, at.z));
            } else if (property == "Color" && object != nullptr) {
                log.add(std::format("details: {} shines in {}", object->name,
                                    coil::widgets::hexOf(object->color.value_or(Color{}), false)));
            }
        });
    return [details, tree = editor.outliner, &scene, edits, defer = std::move(defer),
            reportError = std::move(reportError)](std::optional<coil::widgets::TreeItemId> id) {
        defer([details, tree, &scene, edits, reportError, id] {
            // Several objects: what they share, the current one last.
            std::vector<coil::widgets::TreeItemId> many = tree->selection().ids();
            if (id && std::ranges::contains(many, *id)) {
                std::erase(many, *id);
                many.push_back(*id);
            }
            std::vector<coil::widgets::PropertySection> sections;
            if (many.size() > 1) {
                sections = detailsOfMany(scene, many, edits);
            } else if (id) {
                sections = detailsOf(scene, *id, edits);
            }
            const Expected<void> shown = details->setSections(sections);
            if (!shown) {
                reportError(shown.error());
            }
        });
    };
}

/// Lets the selected objects of `scene` be dragged into groups and beside others in `tree`, logging
/// "outliner: moved Sun into Props" or "outliner: moved 2 objects beside Crate".
void connectSceneDragging(coil::widgets::TreeView& tree, std::vector<SceneObject>& scene,
                          SceneHistory& history, EventLog& log) {
    const auto movedIds = [](const coil::widgets::ItemDrop& drop) {
        const auto* const ids = drop.payload.get<std::vector<coil::widgets::TreeItemId>>();
        return ids != nullptr ? *ids : std::vector<coil::widgets::TreeItemId>{};
    };
    const auto placeOf = [](const coil::widgets::ItemDrop& drop) {
        return ScenePlace{.target = drop.item.value_or(coil::widgets::TreeItemId{}),
                          .place = drop.place};
    };
    tree.setDragging(
        {.start = [&tree, &scene] -> std::optional<coil::core::DragPayload> {
             const std::vector<coil::widgets::TreeItemId>& ids = tree.selection().ids();
             const SceneObject* const first = findObject(scene, ids.front());
             if (first == nullptr) {
                 return std::nullopt;
             }
             return coil::core::DragPayload{
                 ids.size() == 1 ? first->name : std::format("{} objects", ids.size()), ids};
         },
         .accepts =
             [&scene, movedIds, placeOf](const coil::widgets::ItemDrop& drop) {
                 return canMove(scene, movedIds(drop), placeOf(drop));
             },
         .onDrop =
             [&tree, &scene, &history, &log, movedIds,
              placeOf](const coil::widgets::ItemDrop& drop) {
                 const ScenePlace to = placeOf(drop);
                 history.change("Move in outliner",
                                [&] { moveObjects(scene, movedIds(drop), to); });
                 // These labels are on show already, so they can be measured.
                 const bool shown = tree.setItems(outlineOf(scene)).has_value();
                 COIL_EXPECTS(shown);
                 if (to.place == coil::widgets::DropPlace::On) {
                     tree.setExpanded(to.target, true);
                 }
                 const SceneObject* const target = findObject(scene, to.target);
                 log.add(std::format("outliner: moved {} {} {}", drop.payload.label(),
                                     to.place == coil::widgets::DropPlace::On ? "into" : "beside",
                                     target != nullptr ? target->name : std::string{}));
             }});
}

/// How the outliner reaches the details: the panel, and what connectDetails() returned.
/// Selects `ids` in the outliner and on the icons, `current` (one of them, or nullopt) as the item
/// whose details show, and shows them.
void shareSelection(coil::widgets::TreeView& tree, SceneIcons& icons,
                    std::vector<coil::widgets::TreeItemId> ids,
                    std::optional<coil::widgets::TreeItemId> current,
                    const std::function<void(std::optional<coil::widgets::TreeItemId>)>& show) {
    if (current && std::ranges::contains(ids, *current)) {
        std::erase(ids, *current);
        ids.push_back(*current); // The last is the outliner's current item.
    }
    icons.setSelection(ids);
    tree.selectItems(std::move(ids));
    show(tree.selected());
}

/// Selects the objects whose icons lie in `area`, as a rectangle drawn out over the view does: in
/// place of the selection, or added to it. The nearest becomes the current one. Logs "viewport:
/// selected 2 objects in a rectangle", "viewport: added 2 objects to the selection" or
/// "viewport: selection cleared".
void selectInRectangle(coil::widgets::TreeView& tree, SceneIcons& icons,
                       coil::foundation::Rect area, bool adds,
                       const std::function<void(std::optional<coil::widgets::TreeItemId>)>& show,
                       EventLog& log) {
    const std::vector<coil::widgets::TreeItemId> taken = icons.iconsIn(area); // Nearest first.
    std::vector<coil::widgets::TreeItemId> ids;
    if (adds) {
        ids = tree.selection().ids();
    }
    ids.insert(ids.end(), taken.rbegin(), taken.rend());
    const std::optional<coil::widgets::TreeItemId> current =
        taken.empty() ? tree.selected() : std::optional{taken.front()};
    shareSelection(tree, icons, std::move(ids), current, show);
    if (adds) {
        log.add(std::format("viewport: added {} objects to the selection", taken.size()));
    } else if (taken.empty()) {
        log.add("viewport: selection cleared");
    } else {
        log.add(std::format("viewport: selected {} objects in a rectangle", taken.size()));
    }
}

/// What the 3D view does with the pointer: a drag with the command modifier draws out a selection
/// rectangle (selectInRectangle), any other drag or the wheel moves the camera, then calls
/// `cameraMoved`. Borrows everything, which must outlive the view's input.
void connectViewInput(const Editor& editor, CameraController& controller, BoxSelect& boxSelect,
                      const std::function<void()>& cameraMoved,
                      const std::function<void(std::optional<coil::widgets::TreeItemId>)>& show,
                      EventLog& log) {
    editor.viewport->setOnInput(
        [&controller, &boxSelect, &cameraMoved, &show, &log, viewport = editor.viewport,
         outliner = editor.outliner,
         icons = editor.icons](const coil::core::RoutedIntent& event) -> coil::core::Reply {
            const BoxSelect::Outcome box = boxSelect.handle(event);
            if (box.reply.isHandled()) {
                icons->setMarquee(boxSelect.rect());
                if (box.finished) {
                    selectInRectangle(*outliner, *icons, *box.finished, box.adds, show, log);
                }
                return box.reply;
            }
            const CameraController::Outcome outcome =
                controller.handle(event, viewport->contentBounds());
            if (outcome.moved) {
                cameraMoved();
            }
            return outcome.reply;
        });
}

struct OutlinerDetails {
    coil::widgets::DetailsPanel* panel;
    std::function<void(std::optional<coil::widgets::TreeItemId>)> show;
};

/// Reports what the user does in the outliner and on the scene icons to `log`, one line each:
/// "outliner: selected Sun (light)", "outliner: selection cleared", "outliner: unfolded Lights",
/// "outliner: folded Lights", "outliner: activated Crate (mesh)", "viewport: selected Sun (light)".
/// The two share one selection: picking an icon selects (and reveals) its row, and selecting rows
/// highlights their icons; with the command modifier an icon is added to the selection or taken out
/// ("viewport: added Sun (light) to the selection", "viewport: took Sun (light) out of the
/// selection"). Activating a camera also calls `viewFromCamera`. A double click on a name
/// changes it: "outliner: renamed Sun to Moon".
void connectOutliner(coil::widgets::TreeView& tree, SceneIcons& icons,
                     std::vector<SceneObject>& scene, SceneHistory& history, EventLog& log,
                     std::function<void()> viewFromCamera, OutlinerDetails details) {
    tree.setRename(
        [&tree, &scene, &history, &log, panel = details.panel](coil::widgets::TreeItemId id,
                                                               const std::string& name) {
            history.change("Rename",
                           [&] { renameInScene(tree, scene, log, "outliner", id, name); });
            panel->refresh();
        },
        nullptr);
    connectSceneDragging(tree, scene, history, log);
    icons.setOnSelect([&tree, &icons, &scene, &log,
                       show = details.show](coil::widgets::TreeItemId id, bool toggled) {
        const SceneObject* const object = findObject(scene, id);
        const std::string name = object != nullptr ? describe(*object) : std::string{};
        if (!toggled) {
            tree.select(id);
            show(id);
            log.add(std::format("viewport: selected {}", name));
            return;
        }
        const bool added = icons.isSelected(id);
        std::optional<coil::widgets::TreeItemId> current = tree.selected();
        if (added) {
            current = id;
        } else if (current == id) {
            current =
                icons.selection().empty() ? std::nullopt : std::optional{icons.selection().back()};
        }
        shareSelection(tree, icons, icons.selection(), current, show);
        log.add(added ? std::format("viewport: added {} to the selection", name)
                      : std::format("viewport: took {} out of the selection", name));
    });
    tree.setOnSelect([&tree, &icons, &scene, &log,
                      show = std::move(details.show)](std::optional<coil::widgets::TreeItemId> id) {
        icons.setSelection(tree.selection().ids());
        show(id);
        const SceneObject* object = id ? findObject(scene, *id) : nullptr;
        log.add(object != nullptr ? std::format("outliner: selected {}", describe(*object))
                                  : std::string{"outliner: selection cleared"});
    });
    tree.setOnExpand([&scene, &log](coil::widgets::TreeItemId id, bool expanded) {
        if (const SceneObject* object = findObject(scene, id)) {
            log.add(std::format("outliner: {} {}", expanded ? "unfolded" : "folded", object->name));
        }
    });
    tree.setOnActivate(
        [&scene, &log, viewFromCamera = std::move(viewFromCamera)](coil::widgets::TreeItemId id) {
            const SceneObject* object = findObject(scene, id);
            if (object == nullptr) {
                return;
            }
            log.add(std::format("outliner: activated {}", describe(*object)));
            if (object->kind == SceneKind::Camera) {
                viewFromCamera();
            }
        });
}

/// Wires the view toolbar: zoom in and out towards the middle of `viewport`, reset the camera, and
/// show or hide `icons`, logging "view: zoom in", "view: zoom out", "view: reset", "view: scene
/// icons shown" or "view: scene icons hidden". `cameraMoved`, borrowed, follows every camera
/// change.
void connectToolbar(ViewToolbar& toolbar, const coil::widgets::Viewport& viewport,
                    SceneIcons& icons, CameraController& controller, EventLog& log,
                    const std::function<void()>& cameraMoved) {
    toolbar.setOnAction(
        [&toolbar, &viewport, &icons, &controller, &log, &cameraMoved](ViewAction action) {
            switch (action) {
            case ViewAction::ZoomIn:
            case ViewAction::ZoomOut:
                controller.zoom(action == ViewAction::ZoomIn ? 1.0F : -1.0F,
                                viewport.contentBounds().size);
                log.add(action == ViewAction::ZoomIn ? "view: zoom in" : "view: zoom out");
                cameraMoved();
                break;
            case ViewAction::ResetView:
                controller.reset();
                log.add("view: reset");
                cameraMoved();
                break;
            case ViewAction::ToggleIcons:
                icons.setShown(!icons.isShown());
                toolbar.setIconsShown(icons.isShown());
                log.add(icons.isShown() ? "view: scene icons shown" : "view: scene icons hidden");
                break;
            }
        });
}

/// (outliner / details) | (main tab stack / status bar), split by draggable dividers: the top of
/// the window.
Expected<std::unique_ptr<coil::core::Widget>>
buildEditor(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
            coil::render::FontId font, const std::vector<SceneObject>& scene, Editor& editor,
            std::unique_ptr<coil::core::Widget> main) {
    Expected<std::unique_ptr<Panel>> outliner = buildOutliner(context, shaper, font, scene, editor);
    if (!outliner) {
        return std::unexpected{outliner.error()};
    }
    auto details = std::make_unique<Panel>(context, kPanel);
    editor.detailsView = &details->addChild(std::make_unique<coil::widgets::ScrollView>(context));
    std::unique_ptr<coil::widgets::Splitter> left = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Vertical, std::move(*outliner), std::move(details));
    left->setFraction(kOutlinerHeight);
    left->setMinimums({.first = kMinView, .second = kMinStatus});
    Expected<std::unique_ptr<Panel>> statusBar = buildStatusBar(context, shaper, font, editor);
    if (!statusBar) {
        return std::unexpected{statusBar.error()};
    }
    std::unique_ptr<coil::widgets::Splitter> right = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Vertical, std::move(main), std::move(*statusBar));
    right->setFraction(kViewportFraction);
    right->setMinimums({.first = kMinView, .second = kMinStatus});
    std::unique_ptr<coil::widgets::Splitter> root = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Horizontal, std::move(left), std::move(right));
    root->setFraction(kOutlinerFraction);
    root->setMinimums({.first = kMinPanel, .second = kMinView});
    return root;
}

/// Keeps the viewport's surface the size of its content and the scene in it up to date. Runs after
/// each layout of the window showing the viewport, before paint, so a resized view never shows a
/// stretched frame. The surface belongs to that window's renderer: when the viewport moves to
/// another window, release() it (with the old renderer current) and the next update makes a new
/// one in the new window's renderer.
class SceneView {
public:
    SceneView(coil::platform::WindowSystem& windows, coil::widgets::Viewport& viewport,
              const CameraController& controller)
        : m_windows{&windows}
        , m_viewport{&viewport}
        , m_controller{&controller} {}

    SceneView(const SceneView&) = delete;
    SceneView& operator=(const SceneView&) = delete;
    SceneView(SceneView&&) = delete;
    SceneView& operator=(SceneView&&) = delete;

    ~SceneView() = default;

    /// The window whose renderer holds the surface, if there is one.
    [[nodiscard]] std::optional<coil::platform::WindowId> window() const noexcept {
        return m_surface ? std::optional{m_window} : std::nullopt;
    }

    /// Destroys the surface, if any; call with its renderer current.
    [[nodiscard]] Expected<void> release() {
        if (!m_surface) {
            return {};
        }
        const coil::render::SurfaceId surface = *m_surface;
        m_surface.reset();
        m_size = {};
        m_viewport->setSurface(std::nullopt);
        return m_renderer->destroySurface(surface);
    }

    /// The camera moved: redraw the scene with the next frame.
    void cameraMoved() {
        m_stale = true;
        m_viewport->invalidate();
    }

    /// Sizes the surface in `window`'s `renderer` and redraws the scene into it with `scene` if
    /// needed. Internal error if the surface is still in another renderer (release() it first).
    [[nodiscard]] Expected<void> update(coil::platform::WindowId window,
                                        coil::render::RenderBackend& renderer,
                                        SceneRenderer& scene) {
        if (m_surface && m_renderer != &renderer) {
            // Releasing it here would run with the wrong renderer current (another GL context).
            return coil::foundation::makeUnexpected(
                coil::ErrorCode::Internal,
                "the viewport's surface is still in another window's renderer");
        }
        m_window = window;
        m_renderer = &renderer;
        const Expected<float> scale = m_windows->displayScale(window);
        if (!scale) {
            return std::unexpected{scale.error()};
        }
        const coil::render::SurfaceSize size = m_viewport->pixelSize(*scale);
        if (Expected<void> sized = resize(size); !sized) {
            return sized;
        }
        if (!m_stale || !m_surface || size.isEmpty()) {
            return {};
        }
        m_stale = false;
        return scene.draw(*m_surface, m_controller->camera(), m_viewport->contentBounds().size);
    }

private:
    [[nodiscard]] Expected<void> resize(coil::render::SurfaceSize size) {
        if (size == m_size && m_surface) {
            return {};
        }
        if (!m_surface) {
            const Expected<coil::render::SurfaceId> made = m_renderer->createSurface(size);
            if (!made) {
                return std::unexpected{made.error()};
            }
            m_surface = *made;
            m_viewport->setSurface(m_surface);
        } else if (Expected<void> resized = m_renderer->resizeSurface(*m_surface, size); !resized) {
            return resized;
        }
        m_size = size;
        m_stale = true;
        return {};
    }

    coil::platform::WindowSystem* m_windows;
    coil::widgets::Viewport* m_viewport;
    const CameraController* m_controller;
    coil::platform::WindowId m_window;
    coil::render::RenderBackend* m_renderer = nullptr;
    std::optional<coil::render::SurfaceId> m_surface;
    coil::render::SurfaceSize m_size{};
    bool m_stale = true;
};

/// Shows one alert at a time over the editor, removed once dismissed.
class Alerts {
public:
    Alerts(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
           coil::render::FontId font, coil::core::Widget& root, Defer defer, EventLog& log)
        : m_context{&context}
        , m_shaper{&shaper}
        , m_font{font}
        , m_root{&root}
        , m_defer{std::move(defer)}
        , m_log{&log} {}

    /// Where focus goes while an alert is shown; set once the window exists.
    void setRouter(coil::core::IntentRouter& router) { m_router = &router; }

    /// Shows `message` under `title`, unless an alert is already shown. Not from inside the
    /// tree's event handling (it changes the tree).
    [[nodiscard]] Expected<void> show(std::string title, std::string message) {
        if (m_shown != nullptr) {
            return {};
        }
        const coil::widgets::TextStyle heading{.font = m_font, .size = kFontSize, .color = kText};
        Expected<std::unique_ptr<coil::widgets::AlertDialog>> dialog =
            coil::widgets::AlertDialog::create(
                *m_context, *m_shaper,
                coil::widgets::AlertDialogStyle{
                    .title = heading,
                    .message = {.font = m_font, .size = kFontSize, .color = kDimText},
                    .button = coil::widgets::ButtonStyle{.text = heading}},
                std::move(title), std::move(message));
        if (!dialog) {
            return std::unexpected{dialog.error()};
        }
        m_log->add(std::format("alert shown: {}: {}", (*dialog)->title().text(),
                               (*dialog)->message().text()));
        m_shown = &m_root->addChild(std::move(*dialog));
        m_shown->setOnDismiss([this] { m_defer([this] { remove(); }); });
        if (m_router != nullptr) {
            return m_router->setFocus(m_shown->okButton().handle());
        }
        return {};
    }

    /// The alert shown, if any.
    [[nodiscard]] const coil::widgets::AlertDialog* shown() const noexcept { return m_shown; }

private:
    void remove() {
        if (m_shown != nullptr) {
            m_root->removeChild(*m_shown);
            m_shown = nullptr;
            m_log->add("alert closed");
        }
    }

    coil::core::UiContext* m_context;
    const coil::render::TextShaper* m_shaper;
    coil::render::FontId m_font;
    coil::core::Widget* m_root;
    Defer m_defer;
    EventLog* m_log;
    coil::core::IntentRouter* m_router = nullptr;
    coil::widgets::AlertDialog* m_shown = nullptr;
};

/// The absolute path of `file`, for showing.
[[nodiscard]] std::string absolutePath(const std::filesystem::path& file) {
    std::error_code error;
    const std::filesystem::path absolute = std::filesystem::absolute(file, error);
    return (error ? file : absolute).lexically_normal().string();
}

/// The editor on top, the bottom tab stack under it, and over both the drag ghost, in a stacking
/// root.
std::unique_ptr<Stack> buildWindowTree(coil::core::UiContext& context,
                                       std::unique_ptr<coil::core::Widget> editor,
                                       std::unique_ptr<coil::core::Widget> bottom,
                                       std::unique_ptr<DragGhost> ghost) {
    auto root = std::make_unique<Stack>(context);
    std::unique_ptr<coil::widgets::Splitter> split = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Vertical, std::move(editor), std::move(bottom));
    split->setFraction(kEditorFraction);
    split->setMinimums({.first = kMinView + kMinStatus, .second = kMinBrowser});
    root->addChild(std::move(split));
    root->addChild(std::move(ghost));
    return root;
}

/// The browser's folders | cards, split by a draggable divider: the File explorer tab.
std::unique_ptr<coil::core::Widget> buildFileExplorer(coil::core::UiContext& context,
                                                      ContentBrowser& browser) {
    std::unique_ptr<coil::widgets::Splitter> content =
        coil::widgets::Splitter::create(context, coil::widgets::SplitAxis::Horizontal,
                                        browser.takeFolderPane(), browser.takeCardGrid());
    content->setFraction(kFolderFraction);
    content->setMinimums({.first = kMinPanel, .second = kMinView});
    return content;
}

/// The panels the app docks: which is which, and the stack each docks back to when the window it
/// was torn off into closes.
struct DockedPanels {
    coil::docking::PanelId viewport;
    coil::docking::PanelId explorer;
    std::vector<std::pair<coil::docking::PanelId, coil::docking::StackId>> homes;
};

/// What docking means for the rest of the app: the viewport's surface and the card icons live in
/// the renderer of the window showing them, the drag ghost goes with the file explorer, and drops
/// reach the viewport only from the same window.
class DockGlue {
public:
    struct Parts {
        coil::core::UiContext* context;
        coil::platform::WindowSystem* windows;
        DemoWindow* main;
        TornOffWindows* torn;
        ContentIcons* icons;
        EventLog* log;
        Defer defer;
        ReportError reportError;
    };

    explicit DockGlue(Parts parts)
        : m_parts{std::move(parts)} {}

    /// Set once they exist, before any window event is handled.
    void bind(coil::docking::DockSpace& space, coil::widgets::Viewport& viewport, SceneView& scene,
              DockedPanels panels, coil::core::WidgetHandle ghost) {
        m_space = &space;
        m_viewport = &viewport;
        m_scene = &scene;
        m_panels = std::move(panels);
        m_ghost = ghost;
    }

    /// The rectangle the drag ghost rings while a card would drop on `target`: the viewport's,
    /// which shows the drop zone; fields ring themselves.
    [[nodiscard]] std::optional<coil::foundation::Rect>
    highlightOf(coil::core::WidgetHandle target) const {
        if (m_viewport == nullptr || target != m_viewport->handle()) {
            return std::nullopt;
        }
        return m_viewport->toRoot(m_viewport->contentBounds());
    }

    /// The drag ghost follows the drags of the window it is in.
    void followDrags() const {
        auto* const ghost = dynamic_cast<DragGhost*>(m_parts.context->resolve(m_ghost));
        if (ghost == nullptr) {
            return;
        }
        if (m_parts.main->root == ghost->parent()) {
            ghost->follow(m_parts.main->ui->router());
        }
        for (std::size_t i = 0; i < m_parts.torn->count(); ++i) {
            if (const DemoWindow& window = m_parts.torn->at(i); window.root == ghost->parent()) {
                ghost->follow(window.ui->router());
            }
        }
    }

    /// A dock change: log it, and move the drag ghost after the current input batch.
    void changed(std::string line) {
        m_parts.log->add(std::move(line));
        m_parts.defer([this] { placeGhost(); });
    }

    /// Puts the drag ghost on top of the window showing the file explorer.
    void placeGhost() {
        coil::core::Widget* ghost = m_parts.context->resolve(m_ghost);
        const std::optional<coil::platform::WindowId> window = windowOf(m_panels.explorer);
        const DemoWindow* target = window ? find(*window) : nullptr;
        if (ghost == nullptr || target == nullptr || ghost->parent() == target->root ||
            ghost->parent() == nullptr) {
            return;
        }
        target->root->addChild(ghost->parent()->takeChild(*ghost));
    }

    /// Gives `window` its after-layout work: the scene if it shows the viewport, then the icons.
    void prepare(DemoWindow& window) {
        window.ui->setAfterLayout([this, shown = &window] { return afterLayout(*shown); });
    }

    /// Before `window` goes (its renderer current): the ghost leaves it, and its surfaces go.
    [[nodiscard]] Expected<void> beforeClose(DemoWindow& window) {
        placeGhost();
        if (m_scene->window() == window.id) {
            if (Expected<void> released = m_scene->release(); !released) {
                return released;
            }
        }
        return m_parts.icons->release(window.rendering->renderer());
    }

    /// The user closed a torn-off window: its tabs dock back where they started (which closes it).
    void closeRequested(coil::platform::WindowId window) {
        const std::optional<coil::docking::StackId> stack = m_space->floatingIn(window);
        const coil::docking::TabStack* floating = stack ? m_space->model().stack(*stack) : nullptr;
        if (floating == nullptr) {
            return;
        }
        const std::vector<coil::docking::PanelId> panels = floating->panels; // it goes away
        for (const coil::docking::PanelId panel : panels) {
            const auto home = std::ranges::find(
                m_panels.homes, panel,
                &std::pair<coil::docking::PanelId, coil::docking::StackId>::first);
            const coil::docking::TabStack* target =
                home == m_panels.homes.end() ? nullptr : m_space->model().stack(home->second);
            if (target == nullptr) {
                continue;
            }
            if (Expected<void> moved = m_space->move(panel, target->id, target->panels.size());
                !moved) {
                m_parts.reportError(moved.error());
                return;
            }
        }
    }

    /// Closes `panel`, keeping its widget so it can be reopened.
    void closePanel(coil::docking::PanelId panel) {
        const coil::docking::Panel* found = m_space->model().panel(panel);
        std::string title = found == nullptr ? std::string{} : found->title;
        Expected<std::unique_ptr<coil::core::Widget>> widget = m_space->close(panel);
        if (!widget) {
            m_parts.reportError(widget.error());
            return;
        }
        m_closed.push_back(
            Closed{.panel = panel, .title = std::move(title), .widget = std::move(*widget)});
    }

    /// The titles of the closed panels, in the order they were closed.
    [[nodiscard]] std::vector<std::string> closedTitles() const {
        std::vector<std::string> titles;
        titles.reserve(m_closed.size());
        for (const Closed& closed : m_closed) {
            titles.push_back(closed.title);
        }
        return titles;
    }

    /// Adds the closed panel `index` (of closedTitles) to the end of `stack` and shows it.
    void reopen(std::size_t index, coil::docking::StackId stack) {
        if (index >= m_closed.size()) {
            return;
        }
        const auto at = std::next(m_closed.begin(), static_cast<std::ptrdiff_t>(index));
        Closed closed = std::move(*at);
        m_closed.erase(at);
        const Expected<coil::docking::PanelId> added =
            m_space->addPanel(stack, closed.title, std::move(closed.widget));
        if (!added) {
            m_parts.reportError(added.error());
            return;
        }
        // The panel is new to the dock space: what the app knew by its old id follows it.
        for (coil::docking::PanelId* id : {&m_panels.viewport, &m_panels.explorer}) {
            if (*id == closed.panel) {
                *id = *added;
            }
        }
        for (auto& home : m_panels.homes) {
            if (home.first == closed.panel) {
                home.first = *added;
            }
        }
        m_parts.log->add(std::format("tab reopened: {}", closed.title));
        if (Expected<void> shown = m_space->activate(*added); !shown) {
            m_parts.reportError(shown.error());
        }
    }

    /// Tears `panel` off into a new window at `at` in `window` (root DIPs).
    void floatPanel(coil::docking::PanelId panel, coil::platform::WindowId window,
                    coil::foundation::Point at) {
        const Expected<coil::platform::ScreenPoint> origin = m_parts.windows->position(window);
        if (!origin) {
            m_parts.reportError(origin.error());
            return;
        }
        const coil::platform::ScreenPoint screen{
            .x = origin->x + static_cast<std::int32_t>(std::lround(at.x)),
            .y = origin->y + static_cast<std::int32_t>(std::lround(at.y))};
        if (const Expected<coil::docking::StackId> torn = m_space->tearOff(panel, screen); !torn) {
            m_parts.log->add(std::format("could not float the tab: {}", torn.error().message()));
        }
    }

    /// Whether `panel` can float into a window of its own: not if it already is alone in one.
    [[nodiscard]] bool canFloat(coil::docking::PanelId panel) const {
        const std::optional<coil::docking::StackId> stack = m_space->model().stackOf(panel);
        const coil::docking::TabStack* found = stack ? m_space->model().stack(*stack) : nullptr;
        return found != nullptr && (!found->floating.has_value() || found->panels.size() != 1);
    }

    /// The stacks other than `stack` that have tabs.
    [[nodiscard]] std::vector<coil::docking::StackId>
    othersWithTabs(coil::docking::StackId stack) const {
        std::vector<coil::docking::StackId> others;
        for (const coil::docking::TabStack& each : m_space->model().stacks()) {
            if (each.id != stack && !each.panels.empty()) {
                others.push_back(each.id);
            }
        }
        return others;
    }

    /// Moves every tab of every other stack into `stack`.
    void dockAllInto(coil::docking::StackId stack) {
        for (const coil::docking::StackId other : othersWithTabs(stack)) {
            if (Expected<void> docked = m_space->dockAll(other, stack); !docked) {
                m_parts.reportError(docked.error());
                return;
            }
        }
    }

    /// Before a frame: if the viewport left the window whose renderer holds its surface, the
    /// surface goes (with that renderer current), to be made again in the new window.
    [[nodiscard]] Expected<void> beforeFrame() {
        const std::optional<coil::platform::WindowId> bound = m_scene->window();
        if (!bound || bound == windowOf(m_panels.viewport)) {
            return {};
        }
        const DemoWindow* old = find(*bound);
        if (old == nullptr) {
            return {};
        }
        if (Expected<void> current = old->rendering->makeCurrent(); !current) {
            return current;
        }
        return m_scene->release();
    }

private:
    [[nodiscard]] std::optional<coil::platform::WindowId>
    windowOf(coil::docking::PanelId panel) const {
        const std::optional<coil::docking::StackId> stack = m_space->model().stackOf(panel);
        return stack ? m_space->windowOf(*stack) : std::nullopt;
    }

    [[nodiscard]] DemoWindow* find(coil::platform::WindowId id) const {
        return id == m_parts.main->id ? m_parts.main : m_parts.torn->find(id);
    }

    [[nodiscard]] Expected<void> afterLayout(const DemoWindow& window) {
        if (windowOf(m_panels.viewport) == window.id) {
            if (Expected<void> updated = m_scene->update(window.id, window.rendering->renderer(),
                                                         window.rendering->scene());
                !updated) {
                return updated;
            }
        }
        const Expected<float> scale = m_parts.windows->displayScale(window.id);
        if (!scale) {
            return std::unexpected{scale.error()};
        }
        return m_parts.icons->use(window.rendering->renderer(), *scale);
    }

    /// A closed panel: its old id, its title and its widget, kept to reopen it.
    struct Closed {
        coil::docking::PanelId panel;
        std::string title;
        std::unique_ptr<coil::core::Widget> widget;
    };

    Parts m_parts;
    coil::docking::DockSpace* m_space = nullptr;
    coil::widgets::Viewport* m_viewport = nullptr;
    SceneView* m_scene = nullptr;
    DockedPanels m_panels;
    coil::core::WidgetHandle m_ghost;
    std::vector<Closed> m_closed;
};

/// The app's context menus: a ContextMenu over each window's widgets (its root's last child when
/// added), opened where the user asked for one and given the keyboard.
class Menus {
public:
    Menus(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
          coil::render::FontId font, DemoWindow& main, const TornOffWindows& torn,
          ReportError reportError)
        : m_context{&context}
        , m_shaper{&shaper}
        , m_font{font}
        , m_main{&main}
        , m_torn{&torn}
        , m_reportError{std::move(reportError)} {}

    /// Puts a closed menu on top of `window`'s widgets.
    void attach(const DemoWindow& window) {
        std::erase_if(m_menus, [this](const Entry& entry) {
            return m_context->resolve(entry.menu) == nullptr; // its window has closed
        });
        std::unique_ptr<coil::widgets::ContextMenu> menu = coil::widgets::ContextMenu::create(
            *m_context, *m_shaper,
            coil::widgets::ContextMenuStyle{
                .text = {.font = m_font, .size = kFontSize, .color = kText}});
        m_menus.push_back(Entry{.window = window.id, .menu = menu->handle()});
        window.root->addChild(std::move(menu));
    }

    /// Opens `items` at `at` (root DIPs) in `window`'s menu.
    void open(coil::platform::WindowId window, coil::foundation::Point at,
              std::vector<coil::widgets::MenuItem> items) {
        const DemoWindow* target = window == m_main->id ? m_main : m_torn->find(window);
        coil::widgets::ContextMenu* menu = find(window);
        if (target == nullptr || menu == nullptr || items.empty()) {
            return;
        }
        if (Expected<void> opened = menu->open(at, std::move(items)); !opened) {
            m_reportError(opened.error());
            return;
        }
        if (target->ui != nullptr) {
            if (Expected<void> focused = target->ui->router().setFocus(menu->handle()); !focused) {
                m_reportError(focused.error());
            }
        }
    }

private:
    struct Entry {
        coil::platform::WindowId window;
        coil::core::WidgetHandle menu;
    };

    [[nodiscard]] coil::widgets::ContextMenu* find(coil::platform::WindowId window) const {
        const auto found = std::ranges::find(m_menus, window, &Entry::window);
        return found == m_menus.end()
                   ? nullptr
                   : dynamic_cast<coil::widgets::ContextMenu*>(m_context->resolve(found->menu));
    }

    coil::core::UiContext* m_context;
    const coil::render::TextShaper* m_shaper;
    coil::render::FontId m_font;
    DemoWindow* m_main;
    const TornOffWindows* m_torn;
    ReportError m_reportError;
    std::vector<Entry> m_menus;
};

/// The items of a dock tab bar's menu: Close, Float in new window and Dock all here (the last
/// also on the bar beside the tabs), then Reopen for each closed panel. Each runs once the input
/// batch is over, as it changes the tree.
std::vector<coil::widgets::MenuItem> tabMenu(const coil::docking::TabMenuRequest& request,
                                             DockGlue& glue, const Defer& defer) {
    std::vector<coil::widgets::MenuItem> items;
    if (const std::optional<coil::docking::PanelId> panel = request.panel) {
        items.push_back({.label = "Close", .onChoose = [&glue, defer, id = *panel] {
                             defer([&glue, id] { glue.closePanel(id); });
                         }});
        items.push_back({.label = "Float in new window",
                         .onChoose =
                             [&glue, defer, id = *panel, request] {
                                 defer([&glue, id, request] {
                                     glue.floatPanel(id, request.window, request.position);
                                 });
                             },
                         .enabled = glue.canFloat(*panel)});
    }
    items.push_back({.label = "Dock all here",
                     .onChoose =
                         [&glue, defer, stack = request.stack] {
                             defer([&glue, stack] { glue.dockAllInto(stack); });
                         },
                     .enabled = !glue.othersWithTabs(request.stack).empty()});
    const std::vector<std::string> closed = glue.closedTitles();
    for (std::size_t i = 0; i < closed.size(); ++i) {
        items.push_back({.label = std::format("Reopen {}", closed.at(i)),
                         .onChoose =
                             [&glue, defer, i, stack = request.stack] {
                                 defer([&glue, i, stack] { glue.reopen(i, stack); });
                             },
                         .separatorAbove = i == 0});
    }
    return items;
}

/// The items of the node canvas's menu: on a node, Duplicate, Disconnect wires and Delete (for
/// the whole selection, which holds that node); on the empty canvas, an Add item per kind (the
/// node centred where the menu was asked for), Select all and Frame all.
std::vector<coil::widgets::MenuItem> canvasMenu(const CanvasMenuTarget& target,
                                                NodeCanvas& canvas) {
    if (target.node) {
        return {{.label = "Duplicate",
                 .onChoose = [&canvas] { static_cast<void>(canvas.duplicateSelection()); }},
                {.label = "Disconnect wires",
                 .onChoose = [&canvas] { static_cast<void>(canvas.disconnectSelection()); }},
                {.label = "Delete",
                 .onChoose = [&canvas] { static_cast<void>(canvas.deleteSelection()); },
                 .separatorAbove = true}};
    }
    std::vector<coil::widgets::MenuItem> items;
    items.reserve(kNodeKinds.size() + 2);
    for (const NodeKind kind : kNodeKinds) {
        items.push_back({.label = std::format("Add {} node", nodeSpec(kind).title),
                         .onChoose = [&canvas, kind, at = target.position] {
                             static_cast<void>(canvas.drop(kind, at));
                         }});
    }
    items.push_back({.label = "Select all",
                     .onChoose = [&canvas] { canvas.selectAll(); },
                     .enabled = !canvas.nodes().nodes().empty(),
                     .separatorAbove = true});
    items.push_back({.label = "Frame all", .onChoose = [&canvas] { canvas.frameAll(); }});
    return items;
}

/// What "Show details" logs about `file`: its name, kind, size and folder.
[[nodiscard]] std::string details(const ContentFile& file) {
    std::error_code error;
    const std::uintmax_t bytes = std::filesystem::file_size(file.path, error);
    return std::format("details: {}: {} file, {}, in {}", file.path.filename().string(),
                       file.kind == ContentKind::Texture ? "texture" : "FBX",
                       error ? std::string{"size unknown"} : std::format("{} bytes", bytes),
                       file.path.parent_path().string());
}

/// The app's state that the callbacks share, so each captures one reference.
struct Shared {
    DeferredWork deferred;
    std::optional<coil::Error> failure;
};

/// Runs the app in `main`, whose rendering exists, until the user closes it. Torn-off tabs get
/// windows drawn by renderers from `factory`.
Expected<void> runInWindow(coil::platform::WindowSystem& windows,
                           coil::platform::InputSource& input, const RenderingFactory& factory,
                           DemoWindow& main, const coil::render::TextShaper& shaper,
                           coil::render::FontId font, const coil::platform::Clock& clock,
                           const ContentSetup& content, const LogEcho& echo,
                           coil::automation::AutomationService* automation) {
    Expected<ContentNavigator> navigator = ContentNavigator::open(content.root);
    if (!navigator) {
        return std::unexpected{navigator.error()};
    }
    coil::core::UiContext context;
    coil::platform::FrameScheduler scheduler{clock, kFrameInterval};
    context.setFrameScheduler(&scheduler);
    Shared shared;
    const Defer defer = [&shared](std::function<void()> work) {
        shared.deferred.push_back(std::move(work));
    };
    // Reported by the loop on its next iteration.
    const ReportError reportError = [&shared](const coil::Error& error) { shared.failure = error; };
    // Before the widgets: the console borrows it.
    EventLog log{clock};
    log.setEcho(echo);
    // Before the dock space, which closes torn-off windows, and the panels, which draw icons.
    TornOffWindows torn{context, windows, factory, defer, reportError};
    ContentIcons icons{content.textureIcon, content.fbxIcon, kCardIcon};
    DockGlue glue{DockGlue::Parts{.context = &context,
                                  .windows = &windows,
                                  .main = &main,
                                  .torn = &torn,
                                  .icons = &icons,
                                  .log = &log,
                                  .defer = defer,
                                  .reportError = reportError}};
    Expected<std::unique_ptr<coil::docking::DockSpace>> space =
        coil::docking::DockSpace::create(context, shaper, font, kFontSize, windows, torn);
    if (!space) {
        return std::unexpected{space.error()};
    }
    coil::docking::DockSpace::Docked mainDock = (*space)->addStack(main.id);
    coil::docking::DockSpace::Docked bottomDock = (*space)->addStack(main.id);

    std::vector<SceneObject> scene = demoScene();
    SceneHistory sceneHistory{scene};
    Editor editor;
    CameraController controller{homeCamera()};
    BoxSelect boxSelect;
    std::unique_ptr<coil::widgets::Viewport> viewport = coil::widgets::Viewport::create(context);
    editor.icons = &viewport->addChild(std::make_unique<SceneIcons>(
        context, scene, [&controller] { return controller.camera(); }));
    editor.gizmo = &addGizmo(context, *viewport, controller);
    editor.toolbar = &viewport->addChild(std::make_unique<ViewToolbar>(context));
    viewport->setBackground(kViewportFill);
    editor.viewport = viewport.get();
    NodeCanvas* canvas = nullptr; // Owned by the node editor, which lives as long as the app.
    Expected<std::unique_ptr<coil::core::Widget>> nodes = buildNodeEditor(
        context, shaper, font, [&log](std::string line) { log.add(std::move(line)); }, canvas);
    if (!nodes) {
        return std::unexpected{nodes.error()};
    }
    Expected<std::unique_ptr<DragGhost>> ghost = DragGhost::create(
        context, shaper, font, icons,
        [&glue](coil::core::WidgetHandle target) { return glue.highlightOf(target); }, reportError);
    if (!ghost) {
        return std::unexpected{ghost.error()};
    }
    std::unique_ptr<Alerts> alerts;
    // Shows the drop alert for `path` once the input batch is over.
    const auto alertPath = [&alerts, &shared](std::string path) {
        shared.deferred.emplace_back([&alerts, &shared, path = std::move(path)] {
            if (Expected<void> shown = alerts->show(std::string{kDropTitle}, path); !shown) {
                shared.failure = shown.error();
            }
        });
    };
    Expected<std::unique_ptr<ContentBrowser>> browser = ContentBrowser::create(
        context, shaper, font, std::move(*navigator), icons, defer, reportError);
    // A content card dropped on the 3D view: its path, in an alert.
    viewport->setDrop(
        [](const coil::core::DragEvent& event) {
            return event.payload.get<ContentFile>() != nullptr;
        },
        [alertPath, &log, view = viewport.get()](const coil::core::DragEvent& event) {
            const ContentFile& file = *event.payload.get<ContentFile>();
            const coil::foundation::Point at = view->toRoot(event.position);
            log.add(std::format("dropped {} on the viewport at ({:.0f}, {:.0f})",
                                absolutePath(file.path), at.x, at.y));
            alertPath(absolutePath(file.path));
        });
    if (!browser) {
        return std::unexpected{browser.error()};
    }
    (*browser)->setOnFolderChanged([&log](const std::string& location) {
        log.add(std::format("folder opened: {}", location));
    });

    DockedPanels panels;

    struct Tab {
        coil::docking::StackId stack;
        std::string_view title;
        std::unique_ptr<coil::core::Widget> content;
        coil::docking::PanelId* id;
    };

    coil::docking::PanelId nodeEditor;
    coil::docking::PanelId console;
    std::array tabs{
        Tab{.stack = mainDock.stack,
            .title = kMainPanelNames.front(),
            .content = std::move(viewport),
            .id = &panels.viewport},
        Tab{.stack = mainDock.stack,
            .title = kMainPanelNames.back(),
            .content = std::move(*nodes),
            .id = &nodeEditor},
        Tab{.stack = bottomDock.stack,
            .title = kPanelNames.front(),
            .content = buildFileExplorer(context, **browser),
            .id = &panels.explorer},
        Tab{.stack = bottomDock.stack,
            .title = kPanelNames.back(),
            .content = std::make_unique<ConsoleView>(
                context, shaper,
                coil::widgets::TextStyle{.font = font, .size = kFontSize, .color = kDimText}, log,
                reportError),
            .id = &console}};
    for (Tab& tab : tabs) {
        const Expected<coil::docking::PanelId> added =
            (*space)->addPanel(tab.stack, std::string{tab.title}, std::move(tab.content));
        if (!added) {
            return std::unexpected{added.error()};
        }
        *tab.id = *added;
        panels.homes.emplace_back(*added, tab.stack);
    }

    Expected<std::unique_ptr<coil::core::Widget>> top =
        buildEditor(context, shaper, font, scene, editor, std::move(mainDock.view));
    if (!top) {
        return std::unexpected{top.error()};
    }
    const coil::core::WidgetHandle ghostHandle = (*ghost)->handle();
    std::unique_ptr<Stack> root =
        buildWindowTree(context, std::move(*top), std::move(bottomDock.view), std::move(*ghost));
    main.root = root.get();
    coil::widgets::DragLayer* const drag =
        &root->addChild(std::make_unique<coil::widgets::DragLayer>(
            context, shaper,
            coil::widgets::DragLayerStyle{
                .text = {.font = font, .size = kFontSize, .color = kRowText}}));
    alerts = std::make_unique<Alerts>(context, shaper, font, *main.root, defer, log);
    Menus menus{context, shaper, font, main, torn, reportError};
    menus.attach(main);
    canvas->setOnContextMenu([&menus, canvas](const CanvasMenuTarget& target) {
        menus.open(target.window, target.position, canvasMenu(target, *canvas));
    });
    (*browser)->setOnCardMenu([&menus, &log, alertPath](const CardMenuRequest& request) {
        menus.open(request.window, request.position,
                   {{.label = "Open in viewport",
                     .onChoose =
                         [&log, alertPath, file = request.file] {
                             const std::string path = absolutePath(file.path);
                             log.add(std::format("opened in the viewport: {}", path));
                             alertPath(path);
                         }},
                    {.label = "Copy path",
                     .onChoose =
                         [&log, file = request.file] {
                             // Coil has no clipboard yet: the path goes to the console.
                             log.add(std::format("path: {}", absolutePath(file.path)));
                         }},
                    {.label = "Show details",
                     .onChoose = [&log, file = request.file] { log.add(details(file)); },
                     .separatorAbove = true}});
    });

    SceneView view{windows, *editor.viewport, controller};
    glue.bind(**space, *editor.viewport, view, std::move(panels), ghostHandle);
    torn.setHooks(
        [&glue, &menus](DemoWindow& window) {
            glue.prepare(window);
            menus.attach(window);
        },
        [&glue](DemoWindow& window) { return glue.beforeClose(window); });
    (*space)->setOnChange([&glue](std::string line) { glue.changed(std::move(line)); });
    (*space)->setOnTabMenu([&menus, &glue, defer](const coil::docking::TabMenuRequest& request) {
        menus.open(request.window, request.position, tabMenu(request, glue, defer));
    });

    // The scene icons are drawn with the viewport, so the frame it asks for redraws them too.
    const std::function<void()> cameraMoved = [&view, &shared, status = editor.status, &controller,
                                               gizmo = editor.gizmo] {
        view.cameraMoved();
        gizmo->invalidate(); // Its handles follow the camera.
        if (Expected<void> set = status->setText(cameraText(controller.camera())); !set) {
            shared.failure = set.error(); // Reported by the loop on its next iteration.
        }
    };
    editor.reset->setOnClick([&controller, &cameraMoved, &log] {
        log.add("Reset view clicked");
        controller.reset();
        cameraMoved();
    });
    connectToolbar(*editor.toolbar, *editor.viewport, *editor.icons, controller, log, cameraMoved);
    const auto showDetails = connectDetails(context, shaper, font, *main.root, editor, scene,
                                            sceneHistory, log, defer, reportError);
    connectOutliner(*editor.outliner, *editor.icons, scene, sceneHistory, log,
                    [&controller, &cameraMoved] {
                        controller.reset();
                        cameraMoved();
                    },
                    {.panel = editor.details, .show = showDetails});
    connectViewInput(editor, controller, boxSelect, cameraMoved, showDetails, log);
    sceneHistory.setOnRestored([&editor, &scene, &reportError] {
        if (const Expected<void> shown = editor.outliner->setItems(outlineOf(scene)); !shown) {
            reportError(shown.error());
        }
        editor.icons->invalidate();
        editor.details->refresh();
    });
    coil::widgets::ActionSet sceneActions;
    addUndoActions(sceneActions, sceneHistory, log);
    addToolActions(sceneActions, *editor.gizmo, log);
    connectGizmo(editor, scene, sceneHistory, log);

    if (Expected<void> current = main.rendering->makeCurrent(); !current) {
        return current;
    }
    Expected<std::unique_ptr<coil::core::UiWindow>> ui =
        coil::core::UiWindow::create(context, windows, main.rendering->renderer(), main.id,
                                     std::move(root), main.rendering->presentation());
    if (!ui) {
        return std::unexpected{ui.error()};
    }
    main.ui = std::move(*ui);
    alerts->setRouter(main.ui->router());
    glue.prepare(main);
    const coil::automation::ScopedWindow seen{automation, *main.ui, "main"};
    Loop loop{Loop::Parts{
        .input = &input,
        .scheduler = &scheduler,
        .main = &main,
        .torn = &torn,
        .deferred = &shared.deferred,
        .log = &log,
        .failure = &shared.failure,
        .drag = drag,
        .onClose = [&glue](coil::platform::WindowId window) { glue.closeRequested(window); },
        .beforeFrame =
            [&glue, &editor, &scene] {
                aimGizmo(editor, scene); // The selection or its place may have changed.
                glue.followDrags();
                return glue.beforeFrame();
            },
        .shortcuts = &sceneActions}};
    coil::platform::OwnLoopRunner runner{windows};
    const Expected<void> ran = runner.run(loop);
    // Torn-off windows first (each releasing its surfaces), then the main window's surfaces and
    // tree, while everything its widgets borrow is still alive.
    const Expected<void> closed = torn.closeAll();
    Expected<void> released = main.rendering->makeCurrent();
    if (released) {
        released = view.release();
    }
    const Expected<void> iconsReleased = icons.release();
    main.ui.reset();
    const std::array<const Expected<void>*, 4> results{&ran, &closed, &released, &iconsReleased};
    for (const Expected<void>* result : results) {
        if (!*result) {
            return *result;
        }
    }
    return {};
}

} // namespace

Expected<ContentSetup> loadContentSetup(std::string_view root, std::string_view assets,
                                        ImageLoader load) {
    const std::filesystem::path folder{assets};
    Expected<coil::Image> texture = load(folder / kTextureIconFile);
    if (!texture) {
        return std::unexpected{texture.error()};
    }
    Expected<coil::Image> fbx = load(folder / kFbxIconFile);
    if (!fbx) {
        return std::unexpected{fbx.error()};
    }
    return ContentSetup{.root = std::filesystem::path{root},
                        .textureIcon = std::move(*texture),
                        .fbxIcon = std::move(*fbx)};
}

OrbitCamera homeCamera() noexcept {
    return OrbitCamera{Vec3{}, std::numbers::pi_v<float> / 4.0F, 0.55F, 14.0F};
}

std::string cameraText(const OrbitCamera& camera) {
    const Vec3 target = camera.target();
    float yaw = std::remainder(degrees(camera.yaw()), 360.0F);
    if (yaw == -180.0F) {
        yaw = 180.0F;
    }
    return std::format(
        "yaw {:.0f} deg   pitch {:.0f} deg   distance {:.2f}   target ({:.2f}, {:.2f}, "
        "{:.2f})",
        yaw, degrees(camera.pitch()), camera.distance(), target.x, target.y, target.z);
}

int runViewportDemo(coil::platform::WindowSystem& windows, coil::platform::InputSource& input,
                    const RenderingFactory& rendering, const coil::render::TextShaper& shaper,
                    coil::render::FontId font, const coil::platform::Clock& clock,
                    const ContentSetup& content, const LogEcho& echo,
                    coil::automation::AutomationService* automation) {
    const Expected<coil::platform::WindowId> window =
        windows.createWindow({.title = std::string{kTitle}, .size = kSize, .resizable = true});
    if (!window) {
        reportError(window.error());
        return 1;
    }
    DemoWindow main{.id = *window};
    Expected<std::unique_ptr<WindowRendering>> made = rendering(*window);
    Expected<void> ran = made ? Expected<void>{} : std::unexpected{made.error()};
    if (made) {
        main.rendering = std::move(*made);
        ran = runInWindow(windows, input, rendering, main, shaper, font, clock, content, echo,
                          automation);
        main.ui.reset();
        main.rendering.reset(); // The renderer (and a GL context) go before the window.
    }
    const Expected<void> destroyed = windows.destroyWindow(*window);
    if (!ran) {
        reportError(ran.error());
        return 1;
    }
    if (!destroyed) {
        reportError(destroyed.error());
        return 1;
    }
    return 0;
}

} // namespace viewport_demo
