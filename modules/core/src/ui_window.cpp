#include <coil/core/input_mapper.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/tasks/async_result.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace coil::core {

namespace {

/// The render target description matching `window`: its size in DIPs and its display scale.
Expected<render::RenderTargetDesc> currentDesc(const platform::WindowSystem& windows,
                                               platform::WindowId window) {
    const Expected<platform::WindowSize> size = windows.size(window);
    if (!size) {
        return std::unexpected{size.error()};
    }
    const Expected<float> scale = windows.displayScale(window);
    if (!scale) {
        return std::unexpected{scale.error()};
    }
    return render::RenderTargetDesc{
        .size = foundation::Size{.width = static_cast<float>(size->width),
                                 .height = static_cast<float>(size->height)},
        .scale = *scale};
}

/// The root of `widget`'s tree.
const Widget* rootOf(const Widget& widget) {
    const Widget* root = &widget;
    while (root->parent() != nullptr) {
        root = root->parent();
    }
    return root;
}

/// Whether `key` types a character where text is edited.
bool typesText(const platform::KeyPressed& key) {
    const bool character = key.key <= platform::Key::Digit9 || key.key == platform::Key::Space;
    return character && !key.modifiers.control && !key.modifiers.super;
}

/// Whether `event` is a Resized or ScaleChanged event of `window` (rule 2).
bool changesLook(const platform::WindowEvent& event, platform::WindowId window) {
    if (const auto* resized = std::get_if<platform::Resized>(&event)) {
        return resized->window == window;
    }
    if (const auto* scaled = std::get_if<platform::ScaleChanged>(&event)) {
        return scaled->window == window;
    }
    return false;
}

} // namespace

Expected<std::unique_ptr<UiWindow>>
UiWindow::create(UiContext& context, platform::WindowSystem& windows,
                 render::RenderBackend& renderer, platform::WindowId window,
                 std::unique_ptr<Widget> root, std::optional<DirectPresentation> direct) {
    COIL_EXPECTS(context.isUiThread());
    COIL_EXPECTS(root != nullptr);
    COIL_EXPECTS(&root->context() == &context);
    COIL_EXPECTS(context.frameScheduler() != nullptr);
    COIL_EXPECTS(!direct || (direct->createTarget && direct->frameDone));
    const Expected<render::RenderTargetDesc> desc = currentDesc(windows, window);
    if (!desc) {
        return std::unexpected{desc.error()};
    }
    const Expected<render::RenderTargetId> target =
        direct ? direct->createTarget(*desc) : renderer.createTarget(*desc);
    if (!target) {
        return std::unexpected{target.error()};
    }
    if (!direct) {
        context.setPopupWindowsPossible(); // Rule 9.
    }
    auto created = std::make_unique<UiWindow>(ConstructionKey{}, context, windows, renderer, window,
                                              *target, *desc, std::move(root), std::move(direct));
    context.frameScheduler()->requestFrame();
    return created;
}

UiWindow::UiWindow(ConstructionKey /*key*/, UiContext& context, platform::WindowSystem& windows,
                   render::RenderBackend& renderer, platform::WindowId window,
                   render::RenderTargetId target, render::RenderTargetDesc desc,
                   std::unique_ptr<Widget> root, std::optional<DirectPresentation> direct)
    : m_context{&context}
    , m_windows{&windows}
    , m_renderer{&renderer}
    , m_window{window}
    , m_target{target}
    , m_desc{desc}
    , m_root{std::move(root)}
    , m_direct{std::move(direct)}
    , m_router{context, m_root->handle()} {}

UiWindow::~UiWindow() {
    COIL_EXPECTS(m_context->isUiThread());
    for (const PopupWindow& popup : m_popups) {
        closePopup(popup);
    }
    // Rule 6: a destructor can't report the error; the target is gone either way for the caller.
    const bool destroyed = m_renderer->destroyTarget(m_target).has_value();
    static_cast<void>(destroyed);
    m_root.reset();
}

platform::WindowId UiWindow::window() const noexcept {
    return m_window;
}

Widget& UiWindow::root() const noexcept {
    return *m_root;
}

void UiWindow::handleWindowEvent(const platform::WindowEvent& event) {
    COIL_EXPECTS(m_context->isUiThread());
    if (changesLook(event, m_window)) {
        m_context->frameScheduler()->requestFrame();
    }
}

void UiWindow::handleInput(const platform::RawInputEvent& event) {
    static_cast<void>(offerInput(event));
}

bool UiWindow::offerInput(const platform::RawInputEvent& received) {
    COIL_EXPECTS(m_context->isUiThread());
    const platform::RawInputEvent event = fromPopup(received);
    const platform::WindowId target = std::visit([](const auto& raw) { return raw.window; }, event);
    if (target != m_window) {
        return false; // SPEC-0049 rule 1
    }
    const auto* const key = std::get_if<platform::KeyPressed>(&event);
    const Widget* const focused = m_context->resolve(m_router.focused());
    // Control and Command make shortcuts, not characters.
    bool used = key != nullptr && focused != nullptr && focused->takesText() &&
                focused->isEnabled() && typesText(*key);
    for (const Intent& intent : m_mapper.map(event)) {
        // Rule 2 (Q3): replies are not reported; the router's state is observable via router().
        const Reply reply = m_router.route(intent);
        used = used || (key != nullptr && reply.isHandled());
    }
    // SPEC-0051 rule 6: show the router's cursor, asking the window system only on a change. A
    // failed request is asked again with the next input.
    const platform::CursorShape wanted = m_router.cursor();
    if (wanted != m_shownCursor && m_windows->setCursor(m_window, wanted).has_value()) {
        m_shownCursor = wanted;
    }
    syncTextInput();
    return used;
}

void UiWindow::syncTextInput() {
    const WidgetHandle focused = m_router.focused();
    const Widget* const widget = m_context->resolve(focused);
    if (focused != m_textFocus) {
        if (m_textFocusTakesText) {
            // What was being composed belonged to the widget that lost focus. Best effort.
            const bool cancelled = m_windows->cancelComposition(m_window).has_value();
            static_cast<void>(cancelled);
        }
        m_textFocus = focused;
        m_shownTextArea.reset();
    }
    m_textFocusTakesText = widget != nullptr && widget->takesText();
    const std::optional<foundation::Rect> area =
        widget != nullptr ? widget->textInputArea() : std::nullopt;
    // A failed request is made again with the next input or frame.
    if (area && area != m_shownTextArea &&
        m_windows->setTextInputArea(m_window, *area).has_value()) {
        m_shownTextArea = area;
    }
}

void UiWindow::setAfterLayout(std::function<Expected<void>()> afterLayout) {
    m_afterLayout = std::move(afterLayout);
}

InputMapper& UiWindow::inputMapper() noexcept {
    return m_mapper;
}

IntentRouter& UiWindow::router() noexcept {
    return m_router;
}

Expected<void> UiWindow::renderFrame() {
    COIL_EXPECTS(m_context->isUiThread());
    m_context->frameScheduler()->frameBegins();
    if (Expected<void> synced = syncTarget(); !synced) {
        return synced;
    }
    if (Expected<void> drawn = drawFrame(); !drawn) {
        return drawn;
    }
    // Rule 7: a direct target already holds the frame; only showing it is left.
    if (Expected<void> shown = m_direct ? m_direct->frameDone() : showCapture(); !shown) {
        return shown;
    }
    if (Expected<void> shown = drawPopups(); !shown) {
        return shown;
    }
    m_context->frameScheduler()->frameRendered();
    syncTextInput(); // The caret may have moved with the layout.
    return {};
}

Expected<void> UiWindow::syncTarget() {
    const Expected<render::RenderTargetDesc> desc = currentDesc(*m_windows, m_window);
    if (!desc) {
        return std::unexpected{desc.error()};
    }
    if (*desc != m_desc) {
        if (Expected<void> resized = m_renderer->resizeTarget(m_target, *desc); !resized) {
            return resized;
        }
        m_desc = *desc;
    }
    return {};
}

Expected<void> UiWindow::drawFrame() {
    if (Expected<void> laidOut = layout::layoutRoot(*m_root, m_desc.size); !laidOut) {
        return laidOut;
    }
    if (m_afterLayout) {
        if (Expected<void> prepared = m_afterLayout(); !prepared) {
            return prepared; // rule 8
        }
    }
    syncPopups();
    render::DrawList frame;
    m_root->paintTree(frame);
    if (Expected<void> submitted = m_renderer->submit(m_target, frame); !submitted) {
        return submitted;
    }
    return m_renderer->present(m_target);
}

void UiWindow::syncPopups() {
    std::vector<PopupWindow> kept;
    std::vector<Overlay> overlays;
    for (const WidgetHandle handle : m_context->popupRequests()) {
        Widget* const widget = m_context->resolve(handle);
        const bool ours = widget != nullptr && rootOf(*widget) == m_root.get();
        if (!ours || !widget->popupRequest() || !widget->isVisible()) {
            continue;
        }
        const Rect asked = widget->popupRequest()->area;
        const float left = std::floor(asked.left());
        const float top = std::floor(asked.top());
        const Rect area{.origin = {.x = left, .y = top},
                        .size = {.width = std::max(std::ceil(asked.right()) - left, 1.0F),
                                 .height = std::max(std::ceil(asked.bottom()) - top, 1.0F)}};
        const auto open = std::ranges::find(m_popups, handle, &PopupWindow::widget);
        std::optional<PopupWindow> popup;
        if (open != m_popups.end()) {
            popup = *open;
            m_popups.erase(open);
            movePopup(*popup, area);
        } else {
            popup = openPopup(*widget, area, widget->popupRequest()->kind);
        }
        if (popup) {
            widget->setInPopupWindow(true);
            overlays.push_back({.widget = handle, .area = popup->area});
            kept.push_back(*popup);
        }
    }
    for (const PopupWindow& closed : m_popups) {
        closePopup(closed);
    }
    m_popups = std::move(kept);
    m_router.setOverlays(std::move(overlays));
}

std::optional<UiWindow::PopupWindow> UiWindow::openPopup(const Widget& widget, Rect area,
                                                         platform::PopupKind kind) {
    if (m_direct || !m_context->popupWindowsAvailable()) {
        return std::nullopt; // Direct presentation shows one window only.
    }
    const platform::WindowSize size{.width = static_cast<int>(area.size.width),
                                    .height = static_cast<int>(area.size.height)};
    const Expected<platform::WindowId> window = m_windows->createWindow(
        {.size = size,
         .popup = platform::PopupPlacement{.parent = m_window,
                                           .x = static_cast<std::int32_t>(area.left()),
                                           .y = static_cast<std::int32_t>(area.top()),
                                           .kind = kind}});
    if (!window) {
        if (window.error().code() == ErrorCode::Unavailable) {
            m_context->setPopupWindowsUnavailable();
            m_context->frameScheduler()->requestFrame(); // To lay it out within the window.
        }
        return std::nullopt;
    }
    const float scale = m_windows->displayScale(*window).value_or(m_desc.scale);
    const Expected<render::RenderTargetId> target =
        m_renderer->createTarget({.size = area.size, .scale = scale});
    if (!target) {
        const bool destroyed = m_windows->destroyWindow(*window).has_value();
        static_cast<void>(destroyed);
        return std::nullopt;
    }
    return PopupWindow{
        .widget = widget.handle(), .window = *window, .target = *target, .area = area};
}

void UiWindow::movePopup(PopupWindow& popup, Rect area) {
    if (area.size != popup.area.size) {
        const platform::WindowSize size{.width = static_cast<int>(area.size.width),
                                        .height = static_cast<int>(area.size.height)};
        const float scale = m_windows->displayScale(popup.window).value_or(m_desc.scale);
        const bool resized =
            m_windows->setSize(popup.window, size).has_value() &&
            m_renderer->resizeTarget(popup.target, {.size = area.size, .scale = scale}).has_value();
        static_cast<void>(resized); // Shown at its old size until the next change.
    }
    if (area.origin != popup.area.origin) {
        const bool moved =
            m_windows
                ->setPosition(popup.window, {.x = static_cast<std::int32_t>(area.left()),
                                             .y = static_cast<std::int32_t>(area.top())})
                .has_value();
        static_cast<void>(moved);
    }
    popup.area = area;
}

void UiWindow::closePopup(const PopupWindow& popup) {
    if (Widget* const widget = m_context->resolve(popup.widget)) {
        widget->setInPopupWindow(false);
    }
    // Errors are ignored: the popup is gone for the caller either way.
    const bool destroyed = m_renderer->destroyTarget(popup.target).has_value() &&
                           m_windows->destroyWindow(popup.window).has_value();
    static_cast<void>(destroyed);
}

Expected<void> UiWindow::drawPopups() {
    for (const PopupWindow& popup : m_popups) {
        const Widget* const widget = m_context->resolve(popup.widget);
        if (widget == nullptr) {
            continue;
        }
        render::DrawList frame;
        widget->paintArea(frame, popup.area);
        frame.translate(0, {.x = -popup.area.left(), .y = -popup.area.top()});
        if (Expected<void> submitted = m_renderer->submit(popup.target, frame); !submitted) {
            return submitted;
        }
        if (Expected<void> presented = m_renderer->present(popup.target); !presented) {
            return presented;
        }
        if (Expected<void> shown = showCaptureOf(popup.target, popup.window); !shown) {
            return shown;
        }
    }
    return {};
}

platform::RawInputEvent UiWindow::fromPopup(const platform::RawInputEvent& event) const {
    const platform::WindowId from = std::visit([](const auto& raw) { return raw.window; }, event);
    const auto popup = std::ranges::find(m_popups, from, &PopupWindow::window);
    if (popup == m_popups.end()) {
        return event;
    }
    platform::RawInputEvent moved = event;
    std::visit(
        [this, &popup](auto& raw) {
            raw.window = m_window;
            if constexpr (requires { raw.position; }) {
                raw.position.x += popup->area.left();
                raw.position.y += popup->area.top();
            }
        },
        moved);
    return moved;
}

Expected<Image> UiWindow::captureFrame() {
    COIL_EXPECTS(m_context->isUiThread());
    if (m_direct) {
        // After the swap the back buffer holds nothing to read: draw it again, and show nothing.
        if (m_direct->makeCurrent) {
            if (Expected<void> current = m_direct->makeCurrent(); !current) {
                return std::unexpected{current.error()};
            }
        }
        if (Expected<void> drawn = drawFrame(); !drawn) {
            return std::unexpected{drawn.error()};
        }
    }
    tasks::AsyncResult<render::CapturedFrame> capture = m_renderer->capture(m_target);
    if (!capture.isReady()) {
        capture.cancel();
        return makeUnexpected(ErrorCode::Unavailable, "the frame capture is not complete");
    }
    std::optional<Expected<render::CapturedFrame>> outcome = capture.take();
    COIL_EXPECTS(outcome.has_value());
    if (!outcome->has_value()) {
        return std::unexpected{outcome->error()};
    }
    return std::move((*outcome)->image);
}

Expected<void> UiWindow::showCapture() {
    return showCaptureOf(m_target, m_window);
}

Expected<void> UiWindow::showCaptureOf(render::RenderTargetId target, platform::WindowId window) {
    tasks::AsyncResult<render::CapturedFrame> capture = m_renderer->capture(target);
    if (!capture.isReady()) {
        // Rule 5: presenting a capture that completes later needs a UI dispatcher (Q3).
        capture.cancel();
        return makeUnexpected(ErrorCode::Unavailable, "the frame capture is not complete");
    }
    std::optional<Expected<render::CapturedFrame>> outcome = capture.take();
    COIL_EXPECTS(outcome.has_value()); // a ready result's outcome is taken once, here
    if (!outcome->has_value()) {
        return std::unexpected{outcome->error()};
    }
    return m_windows->presentImage(window, (*outcome)->image);
}

} // namespace coil::core
