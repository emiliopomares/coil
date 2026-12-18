#pragma once

#include <coil/core/input_mapper.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/render_backend.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace coil::core {

/// Direct presentation (ADR-0020 decision 5): the renderer draws straight into what the window
/// shows, so UiWindow neither captures nor calls `presentImage`. Chosen by the composition root,
/// e.g. for a GL window whose default framebuffer is the target.
struct DirectPresentation {
    /// Creates the window's render target from its description (DIPs and display scale), e.g. a
    /// framebuffer target bound to the window's default framebuffer. Required.
    std::function<Expected<render::RenderTargetId>(const render::RenderTargetDesc&)> createTarget;
    /// Called after each present to show the frame, e.g. to swap the window's buffers; an embedded
    /// host passes a callback that does nothing. Required.
    std::function<Expected<void>()> frameDone;
    /// Makes the window's GPU context current, for a frame drawn outside renderFrame
    /// (captureFrame). Optional: for a renderer that draws into one window only.
    std::function<Expected<void>()> makeCurrent;
};

/// One window, its render target and its widget tree (EPIC-013, SPEC-0048): lays the tree out at
/// the window's size, paints it and presents it on request, and asks the context's frame scheduler
/// for a frame when the window's size or display scale changes. Owns the root widget and the render
/// target; borrows the window system and the renderer. Neither copyable nor movable. UI thread
/// only.
class UiWindow {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Binds `window` to a new render target of `renderer` with the window's size (DIPs) and
    /// display scale, adopts `root`, and requests a frame (rule 1). With `direct`, the target is
    /// made by `direct->createTarget` and frames are shown by `direct->frameDone` (rule 7).
    /// Errors: those of the window queries (e.g. NotFound) and of creating the target.
    /// Preconditions: on the UI thread; `root` is not null and belongs to `context`; `context` has
    /// a frame scheduler; `windows` and `renderer` outlive the UiWindow; if `direct` is given, both
    /// of its callbacks are set and the target it creates belongs to `renderer`.
    [[nodiscard]] static Expected<std::unique_ptr<UiWindow>>
    create(UiContext& context, platform::WindowSystem& windows, render::RenderBackend& renderer,
           platform::WindowId window, std::unique_ptr<Widget> root,
           std::optional<DirectPresentation> direct = std::nullopt);

    /// For create() only (passkey).
    UiWindow(ConstructionKey key, UiContext& context, platform::WindowSystem& windows,
             render::RenderBackend& renderer, platform::WindowId window,
             render::RenderTargetId target, render::RenderTargetDesc desc,
             std::unique_ptr<Widget> root, std::optional<DirectPresentation> direct);

    /// Destroys the popup windows, the render target (an error is ignored) and the tree (rule 6).
    /// Precondition: on the UI thread.
    ~UiWindow();
    UiWindow(const UiWindow&) = delete;
    UiWindow& operator=(const UiWindow&) = delete;
    UiWindow(UiWindow&&) = delete;
    UiWindow& operator=(UiWindow&&) = delete;

    /// The window this UiWindow presents to.
    [[nodiscard]] platform::WindowId window() const noexcept;
    /// The root of the tree.
    [[nodiscard]] Widget& root() const noexcept;

    /// A Resized or ScaleChanged event of this window requests a frame; anything else is ignored
    /// (rule 2). Precondition: on the UI thread.
    void handleWindowEvent(const platform::WindowEvent& event);

    /// Renders and presents one frame: lays out, paints, submits, presents, captures, shows the
    /// capture in the window and tells the scheduler (rule 3); with direct presentation, calls
    /// frameDone instead of capturing and showing (rule 7). Rule 9: after layout, each widget of
    /// the tree that asks for a popup window (Widget::requestPopupWindow) gets one, a popup of this
    /// window placed where its area is, which shows that part of the tree and whose input reaches
    /// it as if it were this window's; it goes when the widget no longer asks. Where the window
    /// system has no popups, the context learns that there are none
    /// (UiContext::popupWindowsAvailable), and the widget paints with the rest; so too with direct
    /// presentation. Returns the first failing step's
    /// error, leaving the frame due (rule 4); Unavailable if the capture is not complete at once
    /// (rule 5). Precondition: on the UI thread.
    [[nodiscard]] Expected<void> renderFrame();

    /// The frame as the tree shows it now, at the window's pixel size: the last one rendered, or,
    /// with direct presentation (whose buffers swap), the same drawn again without being shown.
    /// Fails with Unavailable if the renderer cannot capture it at once, or with the renderer's
    /// error. Precondition: on the UI thread.
    [[nodiscard]] Expected<Image> captureFrame();

    /// Sets a callback that renderFrame calls after layout and before painting (rule 8): the moment
    /// to size GPU surfaces to the widgets that show them and draw into them. Its error ends the
    /// frame as in rule 4. Replaces any earlier callback; an empty function clears it.
    void setAfterLayout(std::function<Expected<void>()> afterLayout);

    /// Maps `event`, if it belongs to this window, and routes each resulting intent into the tree,
    /// in order (SPEC-0049 rules 1-3). Replies are not reported. Then shows the router's cursor in
    /// the window if it changed (SPEC-0051 rule 6), and tells the window system where the focused
    /// widget's text input area is if it changed; when focus leaves a widget that takes text, the
    /// text an input method was composing for it is dropped. renderFrame does the same after
    /// layout. Precondition: on the UI thread.
    void handleInput(const platform::RawInputEvent& event);
    /// handleInput, telling whether the key pressed is used up: a widget handled it, it moved
    /// focus, or it types into the focused widget. The application runs its shortcuts on the keys
    /// that are not. Always false for other events. Precondition: on the UI thread.
    [[nodiscard]] bool offerInput(const platform::RawInputEvent& received);
    /// The window's input mapper (default bindings at creation), e.g. to change bindings
    /// (SPEC-0049 rule 4).
    [[nodiscard]] InputMapper& inputMapper() noexcept;
    /// The window's intent router, rooted at root(): focus and pointer captors (SPEC-0049).
    [[nodiscard]] IntentRouter& router() noexcept;

private:
    /// Resizes the target if the window's size or scale changed (rule 3).
    [[nodiscard]] Expected<void> syncTarget();
    /// Lays out and paints the tree, then submits and presents it (rule 3).
    [[nodiscard]] Expected<void> drawFrame();
    /// Captures the target and shows the image in the window (rules 3, 5).
    [[nodiscard]] Expected<void> showCapture();
    /// Tells the window system about the focused widget's text input area (see handleInput).
    void syncTextInput();

    /// A popup window showing part of the tree (Widget::requestPopupWindow, rule 9).
    struct PopupWindow {
        WidgetHandle widget;
        platform::WindowId window;
        render::RenderTargetId target;
        foundation::Rect area; ///< What it shows, in root DIPs, on whole DIPs.
    };

    /// Makes, moves and closes popup windows as the widgets of the tree ask, after layout.
    void syncPopups();
    /// A popup window for `widget` showing `area` of kind `kind`, or nullopt where there can be
    /// none.
    [[nodiscard]] std::optional<PopupWindow> openPopup(const Widget& widget, foundation::Rect area,
                                                       platform::PopupKind kind);
    /// Moves `popup` to show `area`.
    void movePopup(PopupWindow& popup, foundation::Rect area);
    /// Destroys its target and its window, and lets its widget paint with the rest again.
    void closePopup(const PopupWindow& popup);
    /// Draws and shows each popup window.
    [[nodiscard]] Expected<void> drawPopups();
    /// Captures `target` and shows the image in `window`.
    [[nodiscard]] Expected<void> showCaptureOf(render::RenderTargetId target,
                                               platform::WindowId window);
    /// `event` as if it were this window's, if it is one of its popup windows'.
    [[nodiscard]] platform::RawInputEvent fromPopup(const platform::RawInputEvent& event) const;

    UiContext* m_context;
    platform::WindowSystem* m_windows;
    render::RenderBackend* m_renderer;
    platform::WindowId m_window;
    render::RenderTargetId m_target;
    render::RenderTargetDesc m_desc;
    std::unique_ptr<Widget> m_root;
    std::optional<DirectPresentation> m_direct;
    std::function<Expected<void>()> m_afterLayout;
    InputMapper m_mapper;
    /// Rooted at m_root, so declared after it.
    IntentRouter m_router;
    /// The cursor the window system last accepted for the window; windows start with Arrow.
    platform::CursorShape m_shownCursor = platform::CursorShape::Arrow;
    /// The focused widget when syncTextInput last ran, and whether it took text.
    WidgetHandle m_textFocus;
    bool m_textFocusTakesText = false;
    /// The text input area the window system last accepted.
    std::optional<foundation::Rect> m_shownTextArea;
    std::vector<PopupWindow> m_popups;
};

} // namespace coil::core
