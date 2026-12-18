#include "click_me.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/label.hpp>

#include <cstdio>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace click_me {

namespace {

using coil::foundation::Expected;

void writeToStderr(std::string_view text) noexcept {
    // A failed write to stderr cannot be reported anywhere, so its result is deliberately unused.
    static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
}

/// Prints "click_me: <Code>[: <message>]" to stderr. Cannot throw.
void reportError(const coil::Error& error) noexcept {
    writeToStderr("click_me: ");
    writeToStderr(coil::foundation::toString(error.code()));
    if (!error.message().empty()) {
        writeToStderr(": ");
        writeToStderr(error.message());
    }
    writeToStderr("\n");
}

/// The root: fills the window with kBackground; its children are stacked over it.
class Background final : public coil::core::Widget {
public:
    explicit Background(coil::core::UiContext& context)
        : Widget(context) {}

protected:
    void paint(coil::render::Painter& painter) const override {
        painter.fillRect(bounds(), kBackground);
    }
};

/// The loop body: quits on a close request, hands window events and input to the window, renders
/// when a frame is due and waits as long as the scheduler allows. Ends with `failure` once set.
class Loop final : public coil::platform::AppDelegate {
public:
    Loop(coil::platform::InputSource& input, coil::platform::FrameScheduler& scheduler,
         coil::core::UiWindow& ui, const std::optional<coil::Error>& failure)
        : m_input{&input}
        , m_scheduler{&scheduler}
        , m_ui{&ui}
        , m_failure{&failure} {}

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
    const std::optional<coil::Error>* m_failure;
};

/// The tree's root and the two widgets the app talks to.
struct Tree {
    std::unique_ptr<coil::core::Widget> root;
    coil::widgets::Button* button = nullptr;
    coil::widgets::Label* counter = nullptr;
};

/// The background, the button centred, the counter label centred kCounterOffset below it.
Expected<Tree> buildTree(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                         coil::render::FontId font) {
    const coil::widgets::TextStyle text{.font = font, .size = kFontSize, .color = kText};
    Expected<std::unique_ptr<coil::widgets::Button>> button = coil::widgets::Button::create(
        context, shaper, coil::widgets::ButtonStyle{.text = text}, "Click me");
    if (!button) {
        return std::unexpected{button.error()};
    }
    if (Expected<void> placed =
            (*button)->setModifiers(coil::layout::ModifierChain{}.then(coil::layout::center()));
        !placed) {
        return std::unexpected{placed.error()};
    }
    Expected<std::unique_ptr<coil::widgets::Label>> label =
        coil::widgets::Label::create(context, shaper, text, counterText(0));
    if (!label) {
        return std::unexpected{label.error()};
    }
    // Centred in the window's lower part: padding of twice the offset at the top moves the centre
    // down by the offset.
    if (Expected<void> placed = (*label)->setModifiers(
            coil::layout::ModifierChain{}
                .then(coil::layout::padding(coil::foundation::Insets{.top = 2.0F * kCounterOffset}))
                .then(coil::layout::center()));
        !placed) {
        return std::unexpected{placed.error()};
    }
    Tree tree{.root = std::make_unique<Background>(context)};
    tree.button = &tree.root->addChild(std::move(*button));
    tree.counter = &tree.root->addChild(std::move(*label));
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

/// Runs the app in `window`, drawing with `rendering`, until the user closes it. Returns the
/// error that ended it, if any.
Expected<void> runInWindow(coil::platform::WindowSystem& windows,
                           coil::platform::InputSource& input, WindowRendering& rendering,
                           coil::platform::WindowId window, const coil::render::TextShaper& shaper,
                           coil::render::FontId font, const coil::platform::Clock& clock,
                           std::ostream& log, coil::automation::AutomationService* automation) {
    coil::core::UiContext context;
    coil::platform::FrameScheduler scheduler{clock, kFrameInterval};
    context.setFrameScheduler(&scheduler);

    Expected<Tree> tree = buildTree(context, shaper, font);
    if (!tree) {
        return std::unexpected{tree.error()};
    }
    int clicks = 0;
    std::optional<coil::Error> failure;
    tree->button->setOnClick([&clicks, &failure, &log, counter = tree->counter] {
        ++clicks;
        const std::string text = counterText(clicks);
        if (Expected<void> set = counter->setText(text); !set) {
            failure = set.error(); // Reported by the loop on its next iteration.
            return;
        }
        log << text << '\n';
    });

    Expected<std::unique_ptr<coil::core::UiWindow>> ui =
        coil::core::UiWindow::create(context, windows, rendering.renderer(), window,
                                     std::move(tree->root), rendering.presentation());
    if (!ui) {
        return std::unexpected{ui.error()};
    }
    const coil::automation::ScopedWindow seen{automation, **ui, "main"};
    Loop loop{input, scheduler, **ui, failure};
    coil::platform::OwnLoopRunner runner{windows};
    return runner.run(loop);
}

} // namespace

std::string counterText(int clicks) {
    return std::format("Clicked {} times", clicks);
}

int runClickMe(coil::platform::WindowSystem& windows, coil::platform::InputSource& input,
               const RenderingFactory& rendering, const coil::render::TextShaper& shaper,
               coil::render::FontId font, const coil::platform::Clock& clock, std::ostream& log,
               coil::automation::AutomationService* automation) {
    const Expected<coil::platform::WindowId> window =
        windows.createWindow({.title = std::string{kTitle}, .size = kSize, .resizable = true});
    if (!window) {
        reportError(window.error());
        return 1;
    }
    Expected<std::unique_ptr<WindowRendering>> made = rendering(*window);
    Expected<void> ran = made ? Expected<void>{} : std::unexpected{made.error()};
    if (made) {
        ran = runInWindow(windows, input, **made, *window, shaper, font, clock, log, automation);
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

int runClickMe(coil::platform::WindowSystem& windows, coil::platform::InputSource& input,
               coil::render::RenderBackend& renderer, const coil::render::TextShaper& shaper,
               coil::render::FontId font, const coil::platform::Clock& clock, std::ostream& log) {
    const RenderingFactory borrowed =
        [&renderer](
            coil::platform::WindowId /*window*/) -> Expected<std::unique_ptr<WindowRendering>> {
        return std::make_unique<BorrowedRendering>(renderer);
    };
    return runClickMe(windows, input, borrowed, shaper, font, clock, log);
}

} // namespace click_me
