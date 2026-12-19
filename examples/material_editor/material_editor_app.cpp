#include "material_editor_app.hpp"

#include "app_shell.hpp"
#include "canvas.hpp"
#include "document.hpp"
#include "editor.hpp"
#include "export_image.hpp"
#include "file_commands.hpp"
#include "material_graph.hpp"
#include "sample.hpp"
#include "shell.hpp"
#include "theme.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/command_router.hpp>
#include <coil/core/property_store.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/value.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/tasks/async_result.hpp>
#include <coil/widgets/actions.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/menu_strip.hpp>
#include <coil/widgets/notification_layer.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/theme.hpp>
#include <coil/widgets/toolbar.hpp>
#include <coil/widgets/tooltip_layer.hpp>
#include <coil/widgets/widget_inspector.hpp>

#include <algorithm>
#include <cstdio>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace material_editor {

namespace {

using coil::foundation::Expected;

void writeToStderr(std::string_view text) noexcept {
    // A failed write to stderr cannot be reported anywhere, so its result is deliberately unused.
    static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
}

/// Prints "material_editor: <Code>[: <message>]" to stderr. Cannot throw.
void reportError(const coil::Error& error) noexcept {
    writeToStderr("material_editor: ");
    writeToStderr(coil::foundation::toString(error.code()));
    if (!error.message().empty()) {
        writeToStderr(": ");
        writeToStderr(error.message());
    }
    writeToStderr("\n");
}

/// The loop's work on the application between input and frames.
class Desk {
public:
    virtual ~Desk() = default;
    Desk() = default;
    Desk(const Desk&) = delete;
    Desk& operator=(const Desk&) = delete;
    Desk(Desk&&) = delete;
    Desk& operator=(Desk&&) = delete;

    /// The user wants to close the window.
    virtual void closeRequested() = 0;
    /// A key that no widget used.
    virtual void keyPressed(const coil::platform::KeyPressed& press) = 0;
    /// After each batch of input. Returns whether to quit.
    [[nodiscard]] virtual Expected<bool> update() = 0;
};

/// The loop body: hands window events and input to the window, lets the desk act, renders when a
/// frame is due and waits as long as the scheduler allows.
class Loop final : public coil::platform::AppDelegate {
public:
    Loop(coil::platform::InputSource& input, coil::platform::FrameScheduler& scheduler,
         coil::core::UiWindow& ui, Desk& desk)
        : m_input{&input}
        , m_scheduler{&scheduler}
        , m_ui{&ui}
        , m_desk{&desk} {}

    [[nodiscard]] Expected<coil::platform::IterationResult>
    iterate(std::span<const coil::platform::WindowEvent> events) override {
        for (const coil::platform::WindowEvent& event : events) {
            if (const auto* close = std::get_if<coil::platform::CloseRequested>(&event);
                close != nullptr && close->window == m_ui->window()) {
                m_desk->closeRequested();
            } else {
                m_ui->handleWindowEvent(event);
            }
        }
        for (const coil::platform::RawInputEvent& raw : m_input->pollInput()) {
            const bool used = m_ui->offerInput(raw);
            const auto* const press = std::get_if<coil::platform::KeyPressed>(&raw);
            if (press != nullptr && !used) {
                m_desk->keyPressed(*press);
            }
        }
        const Expected<bool> quit = m_desk->update();
        if (!quit) {
            return std::unexpected{quit.error()};
        }
        if (*quit) {
            return coil::platform::IterationResult{.wait = std::nullopt, .quit = true};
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
    Desk* m_desk;
};

/// The widget tree, and the views in it.
struct Tree {
    std::unique_ptr<coil::widgets::Panel> root;
    EditorViews views;
    coil::widgets::MenuStrip* menuStrip = nullptr; ///< None where the platform has a menu bar.
    coil::widgets::Toolbar* toolbar = nullptr;
    coil::widgets::WidgetInspector* inspector = nullptr;
    coil::widgets::TooltipLayer* tooltips = nullptr;
};

[[nodiscard]] coil::widgets::Theme themeOf(const AppServices& services) {
    return {.font = services.font, .fontSize = kUiFontSize};
}

/// Gives `widget` its place in a column: `height`, or a share of what is left if that is 0.
void place(coil::core::Widget& widget, float height) {
    coil::layout::ModifierChain chain;
    chain =
        std::move(chain).then(height > 0.0F ? coil::layout::size({.width = 0.0F, .height = height})
                                            : coil::layout::weight(1.0F));
    // The sizes are constants that the factories accept.
    const bool placed = widget.setModifiers(std::move(chain)).has_value();
    COIL_EXPECTS(placed);
}

/// The menus unless the platform has a bar for them, the tool bar, the canvas and the status bar,
/// under the context menu, notifications and tooltips.
Expected<Tree> buildTree(coil::core::UiContext& context, Document& document,
                         const AppServices& services, const TextCache& text,
                         const coil::widgets::ActionSet& actions) {
    const coil::widgets::Theme theme = themeOf(services);
    Tree tree{.root = std::make_unique<coil::widgets::Panel>(context), .views = {}};
    auto rows = coil::widgets::makeColumn(context,
                                          {.crossAxis = coil::layout::CrossAxisAlignment::Stretch});
    if (services.menuBar == nullptr) {
        tree.menuStrip = &rows->addChild(std::make_unique<coil::widgets::MenuStrip>(
            context, *services.shaper, theme.menuStripStyle()));
    }
    tree.toolbar = &rows->addChild(
        std::make_unique<coil::widgets::Toolbar>(context, actions, theme.toolbarStyle()));
    tree.views.canvas = &rows->addChild(
        std::make_unique<MaterialCanvas>(context, document, *services.shaper, services.font));
    place(*tree.views.canvas, 0.0F);
    tree.views.status = &rows->addChild(std::make_unique<StatusBar>(context, text));
    place(*tree.views.status, StatusBar::kHeight);
    tree.root->addChild(std::move(rows));
    tree.views.menu = &tree.root->addChild(
        coil::widgets::ContextMenu::create(context, *services.shaper, theme.menuStyle()));
    if (tree.menuStrip != nullptr) {
        tree.root->addChild(tree.menuStrip->takePopup());
    }
    tree.views.notifications =
        &tree.root->addChild(std::make_unique<coil::widgets::NotificationLayer>(
            context, *services.shaper, *services.clock, theme.notificationStyle()));
    Expected<std::unique_ptr<coil::widgets::WidgetInspector>> inspector =
        coil::widgets::WidgetInspector::create(context, *services.shaper, theme.inspectorStyle());
    if (!inspector) {
        return std::unexpected{inspector.error()};
    }
    tree.inspector = &tree.root->addChild(std::move(*inspector));
    tree.tooltips = &tree.root->addChild(std::make_unique<coil::widgets::TooltipLayer>(
        context, *services.shaper, *services.clock, theme.tooltipStyle()));
    return tree;
}

/// Draws with a renderer it borrows and shows captures.
class BorrowedRendering final : public WindowRendering {
public:
    explicit BorrowedRendering(coil::render::RenderBackend& renderer)
        : m_renderer{&renderer} {}

    [[nodiscard]] coil::render::RenderBackend& renderer() override { return *m_renderer; }

    [[nodiscard]] std::optional<coil::core::DirectPresentation> presentation() override {
        return std::nullopt;
    }

private:
    coil::render::RenderBackend* m_renderer;
};

/// Adds each action of `actions` to `router` as a command named commandIdOf(its label) (one that is
/// taken already is left out), and returns their ids, to offer to agents. A command runs its
/// action if it is enabled then, and gives whether it did. `actions` must outlive the commands.
std::set<std::string, std::less<>> addAsCommands(const coil::widgets::ActionSet& actions,
                                                 coil::core::CommandRouter& router) {
    std::set<std::string, std::less<>> added;
    const std::vector<std::string> taken = router.commands();
    for (const coil::platform::MenuCommand id : actions.ids()) {
        const coil::widgets::Action* const action = actions.find(id);
        std::string name =
            action != nullptr ? coil::widgets::commandIdOf(action->label) : std::string{};
        if (name.empty() || std::ranges::contains(taken, name) || added.contains(name)) {
            continue;
        }
        router.add(name, [&actions, id](const coil::core::Command& /*command*/,
                                        const coil::core::CommandContext& /*call*/) {
            return coil::tasks::AsyncResult<coil::foundation::Value>::ready(
                coil::foundation::Value{actions.run(id)});
        });
        added.insert(std::move(name));
    }
    return added;
}

/// The material editor around its canvas: files, actions, menus and the tool bar. Agents may run
/// its actions as commands (addAsCommands) while it lives.
class MaterialDesk final : public Desk {
public:
    MaterialDesk(coil::core::UiContext& context, const AppServices& services, Document& document,
                 Editor& editor, coil::platform::WindowId window, const Tree& tree,
                 coil::widgets::ActionSet& actions)
        : m_services{&services}
        , m_document{&document}
        , m_window{window}
        , m_canvas{tree.views.canvas}
        , m_menu{tree.views.menu}
        , m_menuStrip{tree.menuStrip}
        , m_menuBar{services.menuBar != nullptr ? services.menuBar : tree.menuStrip}
        , m_toolbar{tree.toolbar}
        , m_inspector{tree.inspector}
        , m_tooltips{tree.tooltips}
        , m_actions{&actions}
        , m_prompt{context, *services.shaper, themeOf(services).dialogStyle(), *tree.root}
        , m_commands{context, *services.ui, m_state}
        , m_files{document,
                  editor,
                  {.files = services.files,
                   .commands = &m_commands,
                   .dialogs = services.dialogs,
                   .window = window,
                   .ask =
                       [this](const std::string& name, std::function<void(UnsavedChoice)> answer) {
                           m_prompt.ask(name, std::move(answer));
                       },
                   .quit = [this] { m_quit = true; }}} {
        addActions(
            actions, editor, m_files, *m_inspector,
            [this] { return m_prompt.isOpen() || m_files.isWaiting(); },
            [this, &editor] {
                const coil::foundation::Rect view = m_canvas->bounds();
                editor.openAddMenu({.x = view.left() + (view.size.width / 2.0F),
                                    .y = view.top() + (view.size.height / 2.0F)},
                                   std::nullopt);
            });
        editor.setChoosePicture([this](NodeId id) { m_files.choosePicture(id); });
        fillToolbar(*m_toolbar);
        m_commands.add(std::string{kExportCommand},
                       exportHandler(document, *services.background, services.files.writeImage));
        m_progress = m_state.bind(
            coil::core::CommandRouter::property(kExportCommand, "progress"),
            [status = tree.views.status](const coil::foundation::Value& value) {
                const auto* const part = value.as<double>();
                status->setProgress(part != nullptr ? std::optional{*part} : std::nullopt);
            });
        m_offer.emplace(services.automation, m_commands, m_state,
                        addAsCommands(actions, m_commands));
    }

    /// Where dialogs take the focus; set once the window exists.
    void setRouter(coil::core::IntentRouter& router) { m_router = &router; }

    void closeRequested() override { m_files.close(); }

    void keyPressed(const coil::platform::KeyPressed& press) override {
        if (m_menuStrip != nullptr && press.key == coil::platform::Key::F10) {
            m_menuStrip->openMenu(0);
            return;
        }
        static_cast<void>(m_actions->run(press));
    }

    [[nodiscard]] Expected<bool> update() override {
        m_services->ui->runPending();
        if (m_menuStrip != nullptr) {
            if (const Expected<void> focused = m_menuStrip->follow(*m_router); !focused) {
                return std::unexpected{focused.error()};
            }
        }
        for (const coil::platform::MenuCommand chosen : m_menuBar->pollChosen()) {
            static_cast<void>(m_actions->run(chosen));
        }
        m_files.poll();
        if (const Expected<void> asked = m_prompt.update(*m_router, m_canvas->handle()); !asked) {
            return std::unexpected{asked.error()};
        }
        if (const Expected<void> focused = focusMenu(); !focused) {
            return std::unexpected{focused.error()};
        }
        m_toolbar->refresh();
        if (const Expected<void> shown = m_inspector->follow(); !shown) {
            return std::unexpected{shown.error()};
        }
        m_tooltips->follow(*m_router);
        m_menuBar->setMenus(m_actions->menus(m_menus));
        if (const Expected<void> titled = updateTitle(); !titled) {
            return std::unexpected{titled.error()};
        }
        return m_quit;
    }

private:
    /// Gives the keyboard to the context menu while it is open, and then back to the canvas.
    [[nodiscard]] Expected<void> focusMenu() {
        if (m_menu->isOpen() == m_menuHasFocus) {
            return {};
        }
        m_menuHasFocus = m_menu->isOpen();
        return m_router->setFocus(m_menuHasFocus ? m_menu->handle() : m_canvas->handle());
    }

    [[nodiscard]] Expected<void> updateTitle() {
        std::string title = std::format("{}{} - {}", nameOf(*m_document),
                                        m_document->isModified() ? " (not saved)" : "", kTitle);
        if (title == m_title) {
            return {};
        }
        m_title = std::move(title);
        return m_services->windows->setTitle(m_window, m_title);
    }

    const AppServices* m_services;
    const Document* m_document;
    coil::platform::WindowId m_window;
    MaterialCanvas* m_canvas;
    coil::widgets::ContextMenu* m_menu;
    coil::widgets::MenuStrip* m_menuStrip;
    coil::platform::MenuBar* m_menuBar; ///< The platform's, or the strip.
    coil::widgets::Toolbar* m_toolbar;
    coil::widgets::WidgetInspector* m_inspector;
    coil::widgets::TooltipLayer* m_tooltips;
    coil::widgets::ActionSet* m_actions;
    coil::core::IntentRouter* m_router = nullptr;
    std::vector<coil::widgets::ActionMenu> m_menus = appMenus();
    UnsavedPrompt m_prompt;
    coil::core::PropertyStore m_state;
    coil::core::CommandRouter m_commands;
    coil::core::PropertyStore::Binding m_progress; ///< The status bar's.
    FileCommands m_files;
    /// Its actions offered to agents; goes before the commands.
    std::optional<coil::automation::ScopedCommands> m_offer;
    std::string m_title;
    bool m_menuHasFocus = false;
    bool m_quit = false;
};

/// Runs the editor in `window` until the user closes it. Returns the error that ended it, if any.
Expected<void> runInWindow(const AppServices& services, WindowRendering& rendering,
                           coil::platform::WindowId window) {
    coil::core::UiContext context;
    coil::platform::FrameScheduler scheduler{*services.clock, kFrameInterval};
    context.setFrameScheduler(&scheduler);
    const TextCache text{*services.shaper, services.font, kUiFontSize};
    Document document;
    coil::widgets::ActionSet actions;
    Expected<Tree> built = buildTree(context, document, services, text, actions);
    if (!built) {
        return std::unexpected{built.error()};
    }
    Tree& tree = *built;
    coil::render::RenderBackend& renderer = rendering.renderer();
    Editor editor{document, tree.views, renderer, services.loadImage, *services.log};
    MaterialDesk desk{context, services, document, editor, window, tree, actions};
    ToolbarIcons icons{*tree.toolbar, renderer, editor, services.assets};
    loadSample(document, editor, services.assets);

    Expected<std::unique_ptr<coil::core::UiWindow>> ui =
        coil::core::UiWindow::create(context, *services.windows, renderer, window,
                                     std::move(tree.root), rendering.presentation());
    if (!ui) {
        return std::unexpected{ui.error()};
    }
    desk.setRouter((*ui)->router());
    if (const Expected<void> focused = (*ui)->router().setFocus(tree.views.canvas->handle());
        !focused) {
        return focused;
    }
    bool framed = false;
    (*ui)->setAfterLayout([&] -> Expected<void> {
        if (!std::exchange(framed, true)) {
            editor.run(Command::FrameAll); // Needs the first layout.
        }
        const Expected<float> scale = services.windows->displayScale(window);
        if (!scale) {
            return std::unexpected{scale.error()};
        }
        const Expected<void> drawn = icons.update(*scale);
        return drawn ? editor.prepareFrame(*scale) : drawn;
    });
    Expected<void> ran;
    {
        const coil::automation::ScopedWindow seen{services.automation, **ui, "main"};
        Loop loop{*services.input, scheduler, **ui, desk};
        coil::platform::OwnLoopRunner runner{*services.windows};
        ran = runner.run(loop);
    }
    const Expected<void> iconsReleased = icons.release();
    const Expected<void> previewsReleased = editor.release();
    ui->reset();
    if (!ran) {
        return ran;
    }
    return iconsReleased ? previewsReleased : iconsReleased;
}

} // namespace

int runMaterialEditor(const AppServices& services, const RenderingFactory& rendering) {
    const Expected<coil::platform::WindowId> window = services.windows->createWindow(
        {.title = std::string{kTitle}, .size = kSize, .resizable = true});
    if (!window) {
        reportError(window.error());
        return 1;
    }
    Expected<std::unique_ptr<WindowRendering>> made = rendering(*window);
    Expected<void> ran = made ? Expected<void>{} : std::unexpected{made.error()};
    if (made) {
        ran = runInWindow(services, **made, *window);
        made->reset(); // The renderer (and a GL context) go before the window.
    }
    const Expected<void> destroyed = services.windows->destroyWindow(*window);
    if (!ran || !destroyed) {
        reportError(ran ? destroyed.error() : ran.error());
        return 1;
    }
    return 0;
}

int runMaterialEditor(const AppServices& services, coil::render::RenderBackend& renderer) {
    return runMaterialEditor(services,
                             [&renderer](coil::platform::WindowId /*window*/)
                                 -> Expected<std::unique_ptr<WindowRendering>> {
                                 return std::make_unique<BorrowedRendering>(renderer);
                             });
}

} // namespace material_editor
