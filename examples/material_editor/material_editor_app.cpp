#include "material_editor_app.hpp"

#include "canvas.hpp"
#include "document.hpp"
#include "editor.hpp"
#include "sample.hpp"
#include "shell.hpp"
#include "theme.hpp"

#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/panels.hpp>

#include <cstdio>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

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

/// The loop body: quits on a close request, hands window events and input to the window, renders
/// when a frame is due and waits as long as the scheduler allows.
class Loop final : public coil::platform::AppDelegate {
public:
    Loop(coil::platform::InputSource& input, coil::platform::FrameScheduler& scheduler,
         coil::core::UiWindow& ui)
        : m_input{&input}
        , m_scheduler{&scheduler}
        , m_ui{&ui} {}

    [[nodiscard]] Expected<coil::platform::IterationResult>
    iterate(std::span<const coil::platform::WindowEvent> events) override {
        for (const coil::platform::WindowEvent& event : events) {
            if (const auto* close = std::get_if<coil::platform::CloseRequested>(&event);
                close != nullptr && close->window == m_ui->window()) {
                return coil::platform::IterationResult{.wait = std::nullopt, .quit = true};
            }
            m_ui->handleWindowEvent(event);
        }
        for (const coil::platform::RawInputEvent& raw : m_input->pollInput()) {
            m_ui->handleInput(raw);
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
};

/// The widget tree, and the views in it.
struct Tree {
    std::unique_ptr<coil::widgets::Panel> root;
    EditorViews views;
};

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

/// The canvas over the status bar, under the context menu.
Tree buildTree(coil::core::UiContext& context, Document& document, const AppServices& services,
               const TextCache& text) {
    Tree tree{.root = std::make_unique<coil::widgets::Panel>(context), .views = {}};
    auto rows = coil::widgets::makeColumn(context,
                                          {.crossAxis = coil::layout::CrossAxisAlignment::Stretch});
    tree.views.canvas = &rows->addChild(
        std::make_unique<MaterialCanvas>(context, document, *services.shaper, services.font));
    place(*tree.views.canvas, 0.0F);
    tree.views.status = &rows->addChild(std::make_unique<StatusBar>(context, text));
    place(*tree.views.status, StatusBar::kHeight);
    tree.root->addChild(std::move(rows));
    tree.views.menu = &tree.root->addChild(coil::widgets::ContextMenu::create(
        context, *services.shaper,
        coil::widgets::ContextMenuStyle{
            .text = {.font = services.font, .size = kUiFontSize, .color = theme::kText}}));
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

/// Runs the editor in `window` until the user closes it. Returns the error that ended it, if any.
Expected<void> runInWindow(const AppServices& services, WindowRendering& rendering,
                           coil::platform::WindowId window) {
    coil::core::UiContext context;
    coil::platform::FrameScheduler scheduler{*services.clock, kFrameInterval};
    context.setFrameScheduler(&scheduler);
    const TextCache text{*services.shaper, services.font, kUiFontSize};
    Document document;
    Tree tree = buildTree(context, document, services, text);
    coil::render::RenderBackend& renderer = rendering.renderer();
    Editor editor{document, tree.views, renderer, services.loadImage, *services.log};
    loadSample(document, editor, services.assets);

    Expected<std::unique_ptr<coil::core::UiWindow>> ui =
        coil::core::UiWindow::create(context, *services.windows, renderer, window,
                                     std::move(tree.root), rendering.presentation());
    if (!ui) {
        return std::unexpected{ui.error()};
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
        return editor.prepareFrame(*scale);
    });
    Loop loop{*services.input, scheduler, **ui};
    coil::platform::OwnLoopRunner runner{*services.windows};
    const Expected<void> ran = runner.run(loop);
    const Expected<void> released = editor.release();
    ui->reset();
    return ran ? released : ran;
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
