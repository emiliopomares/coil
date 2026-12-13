#include "viewport_app.hpp"

#include "camera_controller.hpp"
#include "console_view.hpp"
#include "content_browser.hpp"
#include "content_icons.hpp"
#include "content_model.hpp"
#include "event_log.hpp"
#include "node_canvas.hpp"
#include "node_palette.hpp"
#include "orbit_camera.hpp"
#include "panel_switcher.hpp"

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/alert_dialog.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/dropdown.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/splitter.hpp>
#include <coil/widgets/viewport.hpp>

#include <array>
#include <cmath>
#include <cstddef>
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

/// The loop body: logs every window event and input event, quits on a close request, hands window
/// events and input to the window, runs the work deferred meanwhile, renders when a frame is due
/// and waits as long as the scheduler allows. Ends with `failure` once set.
class Loop final : public coil::platform::AppDelegate {
public:
    Loop(coil::platform::InputSource& input, coil::platform::FrameScheduler& scheduler,
         coil::core::UiWindow& ui, DeferredWork& deferred, EventLog& log,
         const std::optional<coil::Error>& failure)
        : m_input{&input}
        , m_scheduler{&scheduler}
        , m_ui{&ui}
        , m_deferred{&deferred}
        , m_log{&log}
        , m_failure{&failure} {}

    [[nodiscard]] Expected<coil::platform::IterationResult>
    iterate(std::span<const coil::platform::WindowEvent> events) override {
        for (const coil::platform::WindowEvent& event : events) {
            m_log->add(describe(event));
            if (const auto* close = std::get_if<coil::platform::CloseRequested>(&event);
                close != nullptr && close->window == m_ui->window()) {
                return coil::platform::IterationResult{.wait = std::nullopt, .quit = true};
            }
            m_ui->handleWindowEvent(event);
        }
        for (const coil::platform::RawInputEvent& raw : m_input->pollInput()) {
            m_log->add(describe(raw), mergeKey(raw));
            m_ui->handleInput(raw);
        }
        // In order; work deferred by this work waits for the next iteration.
        for (const std::function<void()>& work : std::exchange(*m_deferred, {})) {
            work();
        }
        if (m_failure->has_value()) {
            return std::unexpected{**m_failure};
        }
        if (m_scheduler->frameDue()) {
            if (Expected<void> rendered = m_ui->renderFrame(); !rendered) {
                return std::unexpected{rendered.error()};
            }
        }
        return coil::platform::IterationResult{.wait = m_scheduler->waitBudget(), .quit = false};
    }

private:
    coil::platform::InputSource* m_input;
    coil::platform::FrameScheduler* m_scheduler;
    coil::core::UiWindow* m_ui;
    DeferredWork* m_deferred;
    EventLog* m_log;
    const std::optional<coil::Error>* m_failure;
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

/// The root and the widgets the app talks to.
struct Editor {
    std::unique_ptr<coil::core::Widget> root;
    PanelSwitcher* main = nullptr;                          ///< The viewport or the node editor.
    std::unique_ptr<coil::widgets::DropdownPopup> mainList; ///< main's list, for the top layer.
    coil::widgets::Viewport* viewport = nullptr;
    coil::widgets::Label* status = nullptr;
    coil::widgets::Button* reset = nullptr;
};

/// The outliner: a heading, the scene's items and the "Reset view" button.
Expected<std::unique_ptr<Panel>> buildOutliner(coil::core::UiContext& context,
                                               const coil::render::TextShaper& shaper,
                                               coil::render::FontId font, Editor& editor) {
    const coil::widgets::TextStyle heading{.font = font, .size = kFontSize, .color = kText};
    const coil::widgets::TextStyle item{.font = font, .size = kFontSize, .color = kDimText};
    auto panel = std::make_unique<Panel>(context, kPanel);

    struct Line {
        const coil::widgets::TextStyle* style;
        std::string_view text;
    };

    const std::array lines{Line{.style = &heading, .text = "Scene"},
                           Line{.style = &item, .text = "  World grid"},
                           Line{.style = &item, .text = "  Camera"}};
    float top = kMargin;
    for (const Line& line : lines) {
        Expected<std::unique_ptr<coil::widgets::Label>> label =
            placedLabel(context, shaper, *line.style, std::string{line.text}, top);
        if (!label) {
            return std::unexpected{label.error()};
        }
        panel->addChild(std::move(*label));
        top += kLine;
    }
    Expected<std::unique_ptr<coil::widgets::Button>> reset = coil::widgets::Button::create(
        context, shaper, coil::widgets::ButtonStyle{.text = heading}, "Reset view");
    if (!reset) {
        return std::unexpected{reset.error()};
    }
    if (Expected<void> placed = (*reset)->setModifiers(
            coil::layout::ModifierChain{}
                .then(coil::layout::padding(Insets{.left = kMargin, .top = top + kMargin}))
                .then(coil::layout::align(coil::layout::Alignment::topStart())));
        !placed) {
        return std::unexpected{placed.error()};
    }
    editor.reset = &panel->addChild(std::move(*reset));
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

/// A dropdown offering `names`, the first chosen.
Expected<std::unique_ptr<coil::widgets::Dropdown>>
makeDropdown(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
             coil::render::FontId font, std::span<const std::string_view> names) {
    std::vector<std::string> options;
    options.reserve(names.size());
    for (const std::string_view name : names) {
        options.emplace_back(name);
    }
    return coil::widgets::Dropdown::create(
        context, shaper,
        coil::widgets::DropdownStyle{.text = {.font = font, .size = kFontSize, .color = kText}},
        std::move(options));
}

/// The node editor: its canvas | the palette feeding it, split by a draggable divider.
Expected<std::unique_ptr<coil::core::Widget>>
buildNodeEditor(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                coil::render::FontId font, GraphReport report) {
    Expected<std::unique_ptr<NodeCanvas>> canvas =
        NodeCanvas::create(context, shaper, font, kFontSize, std::move(report));
    if (!canvas) {
        return std::unexpected{canvas.error()};
    }
    Expected<std::unique_ptr<NodePalette>> palette =
        NodePalette::create(context, shaper, font, kFontSize, **canvas);
    if (!palette) {
        return std::unexpected{palette.error()};
    }
    std::unique_ptr<coil::widgets::Splitter> split = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Horizontal, std::move(*canvas), std::move(*palette));
    split->setFraction(kNodeCanvasFraction);
    split->setMinimums({.first = kMinView, .second = kMinPanel});
    return split;
}

/// Outliner | (main panel / status bar), split by two draggable dividers: the top of the window.
/// The main panel shows the viewport or the node editor, which tells `report` about graph changes.
Expected<Editor> buildEditor(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                             coil::render::FontId font, GraphReport report) {
    Editor editor;
    Expected<std::unique_ptr<Panel>> outliner = buildOutliner(context, shaper, font, editor);
    if (!outliner) {
        return std::unexpected{outliner.error()};
    }
    Expected<std::unique_ptr<Panel>> statusBar = buildStatusBar(context, shaper, font, editor);
    if (!statusBar) {
        return std::unexpected{statusBar.error()};
    }
    std::unique_ptr<coil::widgets::Viewport> viewport = coil::widgets::Viewport::create(context);
    viewport->setBackground(kViewportFill);
    editor.viewport = viewport.get();
    Expected<std::unique_ptr<coil::core::Widget>> nodes =
        buildNodeEditor(context, shaper, font, std::move(report));
    if (!nodes) {
        return std::unexpected{nodes.error()};
    }
    Expected<std::unique_ptr<coil::widgets::Dropdown>> dropdown =
        makeDropdown(context, shaper, font, kMainPanelNames);
    if (!dropdown) {
        return std::unexpected{dropdown.error()};
    }
    editor.mainList = (*dropdown)->takePopup();
    std::vector<std::unique_ptr<coil::core::Widget>> panels;
    panels.reserve(kMainPanelNames.size());
    panels.push_back(std::move(viewport));
    panels.push_back(std::move(*nodes));
    auto main =
        std::make_unique<PanelSwitcher>(context, std::move(*dropdown), std::move(panels), 0);
    editor.main = main.get();

    std::unique_ptr<coil::widgets::Splitter> right = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Vertical, std::move(main), std::move(*statusBar));
    right->setFraction(kViewportFraction);
    right->setMinimums({.first = kMinView, .second = kMinStatus});
    std::unique_ptr<coil::widgets::Splitter> root = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Horizontal, std::move(*outliner), std::move(right));
    root->setFraction(kOutlinerFraction);
    root->setMinimums({.first = kMinPanel, .second = kMinView});
    editor.root = std::move(root);
    return editor;
}

/// Keeps the viewport's surface the size of its content and the scene in it up to date. Runs after
/// each layout, before paint, so a resized view never shows a stretched frame.
class SceneView {
public:
    SceneView(coil::platform::WindowSystem& windows, coil::platform::WindowId window,
              coil::render::RenderBackend& renderer, SceneRenderer& scene,
              coil::widgets::Viewport& viewport, const CameraController& controller)
        : m_windows{&windows}
        , m_window{window}
        , m_renderer{&renderer}
        , m_scene{&scene}
        , m_viewport{&viewport}
        , m_controller{&controller} {}

    SceneView(const SceneView&) = delete;
    SceneView& operator=(const SceneView&) = delete;
    SceneView(SceneView&&) = delete;
    SceneView& operator=(SceneView&&) = delete;

    ~SceneView() = default;

    /// Destroys the surface, if any; call once frames have stopped.
    [[nodiscard]] Expected<void> release() {
        if (!m_surface) {
            return {};
        }
        const coil::render::SurfaceId surface = *m_surface;
        m_surface.reset();
        m_viewport->setSurface(std::nullopt);
        return m_renderer->destroySurface(surface);
    }

    /// The camera moved: redraw the scene with the next frame.
    void cameraMoved() {
        m_stale = true;
        m_viewport->invalidate();
    }

    [[nodiscard]] Expected<void> update() {
        const Expected<float> scale = m_windows->displayScale(m_window);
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
        return m_scene->draw(*m_surface, m_controller->camera(), m_viewport->contentBounds().size);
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
    coil::platform::WindowId m_window;
    coil::render::RenderBackend* m_renderer;
    SceneRenderer* m_scene;
    coil::widgets::Viewport* m_viewport;
    const CameraController* m_controller;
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

/// The bottom panel's dropdown, its panels in kPanelNames' order (the content browser's folders |
/// cards, the console) and the log.
struct BottomPanel {
    std::unique_ptr<coil::widgets::Dropdown> dropdown;
    std::unique_ptr<coil::core::Widget> console;
};

/// The window's tree and the widgets the app talks to.
struct WindowTree {
    std::unique_ptr<Stack> root;
    PanelSwitcher* bottom = nullptr;
};

/// The editor on top, the bottom panel (the content browser's folders | cards or the console,
/// picked by a dropdown) under it, and over both the drag ghost and the dropdown's list, in a
/// stacking root.
WindowTree buildWindowTree(coil::core::UiContext& context, Editor& editor, ContentBrowser& browser,
                           BottomPanel bottomPanel, std::unique_ptr<DragGhost> ghost) {
    std::unique_ptr<coil::widgets::Splitter> content =
        coil::widgets::Splitter::create(context, coil::widgets::SplitAxis::Horizontal,
                                        browser.takeFolderPane(), browser.takeCardGrid());
    content->setFraction(kFolderFraction);
    content->setMinimums({.first = kMinPanel, .second = kMinView});
    std::unique_ptr<coil::widgets::DropdownPopup> list = bottomPanel.dropdown->takePopup();
    std::vector<std::unique_ptr<coil::core::Widget>> panels;
    panels.reserve(kPanelNames.size());
    panels.push_back(std::move(content));
    panels.push_back(std::move(bottomPanel.console));
    auto bottom = std::make_unique<PanelSwitcher>(context, std::move(bottomPanel.dropdown),
                                                  std::move(panels), 0);
    WindowTree tree{.root = std::make_unique<Stack>(context), .bottom = bottom.get()};
    std::unique_ptr<coil::widgets::Splitter> split = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Vertical, std::move(editor.root), std::move(bottom));
    split->setFraction(kEditorFraction);
    split->setMinimums({.first = kMinView + kMinStatus, .second = kMinBrowser});
    tree.root->addChild(std::move(split));
    tree.root->addChild(std::move(ghost));
    tree.root->addChild(std::move(editor.mainList));
    tree.root->addChild(std::move(list));
    return tree;
}

/// Runs the app in `window`, drawing with `rendering`, until the user closes it.
Expected<void> runInWindow(coil::platform::WindowSystem& windows,
                           coil::platform::InputSource& input, WindowRendering& rendering,
                           coil::platform::WindowId window, const coil::render::TextShaper& shaper,
                           coil::render::FontId font, const coil::platform::Clock& clock,
                           const ContentSetup& content, const LogEcho& echo) {
    Expected<ContentNavigator> navigator = ContentNavigator::open(content.root);
    if (!navigator) {
        return std::unexpected{navigator.error()};
    }
    coil::core::UiContext context;
    coil::platform::FrameScheduler scheduler{clock, kFrameInterval};
    context.setFrameScheduler(&scheduler);
    DeferredWork deferred;
    const Defer defer = [&deferred](std::function<void()> work) {
        deferred.push_back(std::move(work));
    };
    std::optional<coil::Error> failure;
    // Reported by the loop on its next iteration.
    const ReportError reportError = [&failure](const coil::Error& error) { failure = error; };
    // Before the widgets: the console borrows it.
    EventLog log{clock};
    log.setEcho(echo);

    Expected<Editor> editor =
        buildEditor(context, shaper, font, [&log](std::string line) { log.add(std::move(line)); });
    if (!editor) {
        return std::unexpected{editor.error()};
    }
    ContentIcons icons{rendering.renderer(), content.textureIcon, content.fbxIcon, kCardIcon};
    Expected<std::unique_ptr<DragGhost>> ghost = DragGhost::create(
        context, shaper, font, icons,
        [viewport = editor->viewport,
         main = editor->main] -> std::optional<coil::foundation::Rect> {
            if (main->shown() != 0) {
                return std::nullopt; // The viewport is not on screen.
            }
            return viewport->contentBounds();
        },
        reportError);
    if (!ghost) {
        return std::unexpected{ghost.error()};
    }
    std::unique_ptr<Alerts> alerts;
    Expected<std::unique_ptr<ContentBrowser>> browser = ContentBrowser::create(
        context, shaper, font, std::move(*navigator), icons, **ghost, defer, reportError,
        [&alerts, &defer, &failure, &log](const ContentFile& file, coil::foundation::Point at) {
            log.add(std::format("dropped {} on the viewport at ({:.0f}, {:.0f})",
                                absolutePath(file.path), at.x, at.y));
            defer([&alerts, &failure, path = absolutePath(file.path)] {
                if (Expected<void> shown = alerts->show(std::string{kDropTitle}, path); !shown) {
                    failure = shown.error();
                }
            });
        });
    if (!browser) {
        return std::unexpected{browser.error()};
    }
    (*browser)->setOnFolderChanged([&log](const std::string& location) {
        log.add(std::format("folder opened: {}", location));
    });
    Expected<std::unique_ptr<coil::widgets::Dropdown>> dropdown =
        makeDropdown(context, shaper, font, kPanelNames);
    if (!dropdown) {
        return std::unexpected{dropdown.error()};
    }
    WindowTree tree = buildWindowTree(
        context, *editor, **browser,
        BottomPanel{
            .dropdown = std::move(*dropdown),
            .console = std::make_unique<ConsoleView>(
                context, shaper,
                coil::widgets::TextStyle{.font = font, .size = kFontSize, .color = kDimText}, log,
                reportError)},
        std::move(*ghost));
    tree.bottom->dropdown().setOnSelect([&log, &defer, bottom = tree.bottom](std::size_t index) {
        log.add(std::format("panel switched to {}",
                            *std::next(kPanelNames.begin(), static_cast<std::ptrdiff_t>(index))));
        defer([bottom, index] { bottom->show(index); });
    });
    editor->main->dropdown().setOnSelect([&log, &defer, main = editor->main](std::size_t index) {
        log.add(
            std::format("main panel switched to {}",
                        *std::next(kMainPanelNames.begin(), static_cast<std::ptrdiff_t>(index))));
        defer([main, index] { main->show(index); });
    });
    alerts = std::make_unique<Alerts>(context, shaper, font, *tree.root, defer, log);

    CameraController controller{homeCamera()};
    SceneView view{windows,           window,    rendering.renderer(), rendering.scene(),
                   *editor->viewport, controller};
    const auto cameraMoved = [&view, &failure, status = editor->status, &controller] {
        view.cameraMoved();
        if (Expected<void> set = status->setText(cameraText(controller.camera())); !set) {
            failure = set.error(); // Reported by the loop on its next iteration.
        }
    };
    editor->viewport->setOnInput([&controller, &cameraMoved, viewport = editor->viewport](
                                     const coil::core::RoutedIntent& event) -> coil::core::Reply {
        const CameraController::Outcome outcome =
            controller.handle(event, viewport->contentBounds());
        if (outcome.moved) {
            cameraMoved();
        }
        return outcome.reply;
    });
    editor->reset->setOnClick([&controller, &cameraMoved, &log] {
        log.add("Reset view clicked");
        controller.reset();
        cameraMoved();
    });

    Expected<std::unique_ptr<coil::core::UiWindow>> ui =
        coil::core::UiWindow::create(context, windows, rendering.renderer(), window,
                                     std::move(tree.root), rendering.presentation());
    if (!ui) {
        return std::unexpected{ui.error()};
    }
    alerts->setRouter((*ui)->router());
    (*ui)->setAfterLayout([&view, &icons, &windows, window] -> Expected<void> {
        if (Expected<void> updated = view.update(); !updated) {
            return updated;
        }
        const Expected<float> scale = windows.displayScale(window);
        if (!scale) {
            return std::unexpected{scale.error()};
        }
        return icons.update(*scale);
    });
    Loop loop{input, scheduler, **ui, deferred, log, failure};
    coil::platform::OwnLoopRunner runner{windows};
    const Expected<void> ran = runner.run(loop);
    const Expected<void> released = view.release();
    const Expected<void> iconsReleased = icons.release();
    if (!ran) {
        return ran;
    }
    return released ? iconsReleased : released;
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
                    const ContentSetup& content, const LogEcho& echo) {
    const Expected<coil::platform::WindowId> window =
        windows.createWindow({.title = std::string{kTitle}, .size = kSize, .resizable = true});
    if (!window) {
        reportError(window.error());
        return 1;
    }
    Expected<std::unique_ptr<WindowRendering>> made = rendering(*window);
    Expected<void> ran = made ? Expected<void>{} : std::unexpected{made.error()};
    if (made) {
        ran = runInWindow(windows, input, **made, *window, shaper, font, clock, content, echo);
        made->reset(); // The renderer (and a GL context) go before the window.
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
