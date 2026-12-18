#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::core {

class UiContext;

/// Whether a widget shows, and whether it keeps its place while it does not.
enum class Visibility : std::uint8_t {
    Visible,
    Hidden,   ///< Takes its space, but is neither drawn nor hit.
    Collapsed ///< Takes no space either.
};

/// What a widget asks to show in a popup window of its own (Widget::requestPopupWindow).
struct PopupRequest {
    platform::PopupKind kind = platform::PopupKind::Menu;
    foundation::Rect area; ///< The part of its subtree to show, in root DIPs.

    friend constexpr bool operator==(PopupRequest, PopupRequest) = default;
};

/// Base class of every widget, built-in or custom (ADR-0005 Amendment 1, SPEC-0035). Construction
/// registers the widget in its context; destruction unregisters it and destroys its children
/// (SPEC-0036). Every widget is a layout element (ADR-0019 §6, SPEC-0037): it has a modifier chain,
/// and is measured and arranged by the layout engine. Neither copyable nor movable.
class Widget : public layout::LayoutElement {
public:
    ~Widget() override;
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;
    Widget(Widget&&) = delete;
    Widget& operator=(Widget&&) = delete;

    /// This widget's handle, issued at construction. Never null.
    [[nodiscard]] WidgetHandle handle() const noexcept;
    /// The context this widget is registered in.
    [[nodiscard]] UiContext& context() const noexcept;

    /// Asks for this widget to be repainted: requests a frame from the context's frame scheduler,
    /// if it has one; otherwise does nothing (SPEC-0050 rule 1). Adding, inserting, removing and
    /// taking children invalidate (rule 2). Precondition: on the UI thread.
    void invalidate();

    /// Appends `child` as the last child and takes ownership of it. Returns the child.
    /// Preconditions: on the UI thread; `child` is not null and belongs to this widget's context.
    template <std::derived_from<Widget> W>
    W& addChild(std::unique_ptr<W> child) {
        return insertChild(childCount(), std::move(child));
    }

    /// Inserts `child` before the child at `index` (`index == childCount()` appends) and takes
    /// ownership of it. Returns the child.
    /// Preconditions: as addChild; `index <= childCount()`.
    template <std::derived_from<Widget> W>
    W& insertChild(std::size_t index, std::unique_ptr<W> child) {
        COIL_EXPECTS(child != nullptr);
        W* const raw = child.get();
        insertOwned(index, std::move(child));
        return *raw;
    }

    /// Destroys `child` and its whole subtree: the widget's own destructor first, then its children
    /// last first, each detached before it is destroyed. Their handles go stale.
    /// Preconditions: on the UI thread; `child.parent() == this`.
    void removeChild(Widget& child);

    /// Detaches `child` (with its subtree) and gives up ownership of it. Nothing is destroyed;
    /// every handle in the subtree still resolves. The child has no parent until it is added again.
    /// Preconditions: as removeChild.
    [[nodiscard]] std::unique_ptr<Widget> takeChild(Widget& child);

    /// The parent, or nullptr for a top-level widget.
    [[nodiscard]] Widget* parent() const noexcept;
    /// The number of children.
    [[nodiscard]] std::size_t childCount() const noexcept;
    /// The child at `index`, in order. Precondition: `index < childCount()`.
    [[nodiscard]] Widget& childAt(std::size_t index) const;

    /// Appends this widget and its subtree to `target` (SPEC-0038): a clip to bounds(), this
    /// widget's paint(), its children in order, then the end of the clip. Uses the bounds from the
    /// last layout. Descendants that lie outside the clips around them are left out: nothing of
    /// them would show. Precondition: on the UI thread.
    void paintTree(render::DrawList& target) const;

    /// paintTree for what of this widget's subtree lies in `area` (root DIPs), with a clip to
    /// `area` in place of its bounds: for a part of the tree shown in a popup window of its own,
    /// which may reach past the bounds. Precondition: on the UI thread.
    void paintArea(render::DrawList& target, foundation::Rect area) const;

    /// Asks to show this widget's subtree, cut to `request->area`, in a popup window of its own
    /// above its window, so that it may reach past the window's edges; nullopt takes it back.
    /// UiWindow does so from the next frame on, where it can: isInPopupWindow() says whether it
    /// does, and its parent then leaves it out of paintTree. Precondition: on the UI thread.
    void requestPopupWindow(std::optional<PopupRequest> request);

    [[nodiscard]] const std::optional<PopupRequest>& popupRequest() const noexcept {
        return m_popupRequest;
    }

    /// Whether it shows in a popup window of its own (see requestPopupWindow).
    [[nodiscard]] bool isInPopupWindow() const noexcept { return m_inPopupWindow; }

    /// For UiWindow only.
    void setInPopupWindow(bool shown) noexcept { m_inPopupWindow = shown; }

    /// Sets this widget's own automation id segment (SPEC-0039 rule 3). Fails with InvalidArgument,
    /// keeping the current one, if `segment` is empty or contains '/' or '#'.
    [[nodiscard]] Expected<void> setAutomationId(std::string_view segment);

    /// Sets whether this widget can take focus (SPEC-0044; default false). Precondition: on the UI
    /// thread.
    void setFocusable(bool focusable);

    /// Whether this widget can take focus now (SPEC-0044): it was made focusable, and it is enabled
    /// and visible.
    [[nodiscard]] bool isFocusable() const noexcept;

    /// Enables or disables this widget and everything in it (default enabled). While disabled it
    /// receives no intents, except hover, focus and what a pointer it has captured does; intents
    /// go on to its ancestors. Precondition: on the UI thread.
    void setEnabled(bool enabled);

    /// Whether this widget and all its ancestors are enabled.
    [[nodiscard]] bool isEnabled() const noexcept;

    /// Shows or hides this widget and everything in it (default Visible). Precondition: on the UI
    /// thread.
    void setVisibility(Visibility visibility);

    /// This widget's own visibility, whatever its ancestors'.
    [[nodiscard]] Visibility visibility() const noexcept { return m_visibility; }

    /// Whether this widget and all its ancestors are Visible.
    [[nodiscard]] bool isVisible() const noexcept;

    /// How opaque this widget is with everything in it: 1 (the default) as it is, 0 not drawn, yet
    /// still hit. What overlaps in it shows through (DrawList::fade). Preconditions: on the UI
    /// thread; `opacity` is in [0, 1].
    void setOpacity(float opacity);

    [[nodiscard]] float opacity() const noexcept { return m_opacity; }

    /// How large this widget and everything in it are drawn and hit (default 1), seen from the
    /// top-left corner of bounds(), which stays. Layout is not affected: for a container that gives
    /// the widget more or less room accordingly, see widgets::ScaleBox. What is inside goes on in
    /// its own coordinates: its bounds(), what it paints and the positions of the events it gets
    /// are as if it were not scaled. Between widgets, use root coordinates (toRoot, fromRoot).
    /// Preconditions: on the UI thread; `scale` is finite and above 0.
    void setRenderScale(float scale);

    [[nodiscard]] float renderScale() const noexcept { return m_renderScale; }

    /// From this widget's coordinates to those of the window, and back. They are the same unless
    /// this widget or one around it is scaled.
    [[nodiscard]] foundation::Point toRoot(foundation::Point point) const;
    [[nodiscard]] foundation::Rect toRoot(foundation::Rect rect) const;
    [[nodiscard]] foundation::Point fromRoot(foundation::Point point) const;
    [[nodiscard]] foundation::Rect fromRoot(foundation::Rect rect) const;

    /// This widget and its subtree as plain data, with ids relative to this widget as the root
    /// (SPEC-0039 rules 3-5). Precondition: on the UI thread.
    [[nodiscard]] AutomationNode automationSnapshot() const;

    /// Keeps this widget and its subtree out of screenshots taken for automation (an agent's
    /// screenshot shows a plain box in their place), e.g. for private or licensed content. Widgets
    /// whose automation state is sensitive are kept out too. Default: false.
    void setScreenshotHidden(bool hidden) noexcept { m_screenshotHidden = hidden; }

    [[nodiscard]] bool isScreenshotHidden() const noexcept { return m_screenshotHidden; }

    /// The topmost widget under `position` (DIPs, in the coordinates around this widget) in this
    /// subtree, or nullptr (SPEC-0040). Uses the bounds from the last layout. The pointer is valid
    /// only for the current call (ADR-0005). Precondition: on the UI thread.
    [[nodiscard]] Widget* findWidgetAt(foundation::Point position);
    /// findWidgetAt with `area` (root DIPs) in place of this widget's bounds, for a part of the
    /// tree shown in a popup window of its own (IntentRouter::setOverlays).
    [[nodiscard]] Widget* findWidgetAtWithin(foundation::Point position, foundation::Rect area);

    /// Handles an intent delivered by an IntentRouter (ADR-0007, SPEC-0041): synchronous and fast;
    /// slow work goes through a command (ADR-0014). Default: unhandled.
    [[nodiscard]] virtual Reply onIntent(const RoutedIntent& event);

    /// The mouse cursor this widget wants while the pointer is at `position` (root coordinates,
    /// DIPs) over it, or while it has captured the pointer; nullopt leaves the choice to its parent
    /// (SPEC-0051 rule 4). Uses the bounds from the last layout. Default: nullopt.
    [[nodiscard]] virtual std::optional<platform::CursorShape>
    cursor(foundation::Point position) const;

    /// Whether typing goes into this widget while it has focus. Keys that type a character are then
    /// its own, and not shortcuts of the application (UiWindow::offerInput). Default: false.
    [[nodiscard]] virtual bool takesText() const;

    /// Where the text typed into this widget goes while it has focus: its caret (root coordinates,
    /// DIPs), next to which an input method shows its suggestions (UiWindow). Uses the bounds from
    /// the last layout. Default: nullopt, for none.
    [[nodiscard]] virtual std::optional<foundation::Rect> textInputArea() const;

    /// Sets the text of this widget's tooltip; empty (the default) for none.
    void setTooltip(std::string text) { m_tooltip = std::move(text); }

    /// The tooltip for a pointer at `position` (root coordinates, DIPs) over this widget, or empty
    /// for none of its own. Default: the text set by setTooltip. Override it to explain parts of a
    /// widget that draws them itself.
    [[nodiscard]] virtual std::string tooltip(foundation::Point position) const;

    /// Something to drag from here: asked once, when a pointer pressed at `position` (root
    /// coordinates, DIPs) on this widget or in it has moved far enough with its primary button
    /// down and nothing has captured it. The router then runs the drag, whose pointer sends no
    /// intents until it ends. Default: nothing, which asks the parent.
    [[nodiscard]] virtual std::optional<DragPayload> startDrag(foundation::Point position);

    /// The drag that startDrag began is over: a widget took it, or none did. Default: nothing.
    virtual void dragEnded(bool dropped);

    /// Whether this widget would take what is dragged if it were dropped at the event's position,
    /// which is over it or a descendant that would not. Called for each move: the place to show
    /// where it would go. Default: false, which asks the parent.
    [[nodiscard]] virtual bool dragOver(const DragEvent& event);

    /// What this widget would have taken went elsewhere or the drag was given up: the place to
    /// stop showing it. Not called after takeDrop(). Default: nothing.
    virtual void dragLeft();

    /// Takes what was dragged, right after a dragOver() for the same event that returned true. As
    /// in onIntent, the tree must not change here. Default: nothing.
    virtual void takeDrop(const DragEvent& event);

protected:
    /// Registers this widget in `context`. Precondition: called on `context`'s UI thread.
    explicit Widget(UiContext& context);

    /// The time of the context's frame scheduler, for what changes by itself; nullopt without one,
    /// and then there is nothing to wait for.
    [[nodiscard]] std::optional<platform::Clock::TimePoint> frameTime() const;

    /// Asks for a frame after the one being laid out or painted, e.g. while something moves.
    /// invalidate() asks only for the current one then. Nothing without a frame scheduler.
    void requestNextFrame() const;

    /// Asks for a frame once `delay` has passed, e.g. to blink. Nothing without a frame scheduler.
    /// Precondition: `delay` >= 0.
    void requestFrameAfter(platform::Clock::Duration delay) const;

    /// Default: stack. Measures every child with `constraints` and returns the largest width and
    /// height among them, constrained; with no children, the smallest size `constraints` allow.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Default: stack. Arranges every child in the whole `contentBounds`.
    void arrangeContent(foundation::Rect contentBounds) override;

    /// Called after isEnabled() changed, through this widget or an ancestor: the place to drop a
    /// press or change colours. Must not change the tree. Default: does nothing.
    virtual void enabledChanged();

    /// Draws this widget, in root coordinates (DIPs), typically within bounds() or contentBounds().
    /// Its children are drawn afterwards, on top. Default: draws nothing.
    virtual void paint(render::Painter& painter) const;

    /// What this widget is (ADR-0015, SPEC-0039). Default: role Group, everything else empty or
    /// default. Every widget that shows or does something overrides it.
    [[nodiscard]] virtual AutomationInfo automationInfo() const;
    /// What it draws itself that agents and tests should reach like widgets, e.g. menu items. They
    /// follow its children in snapshots, with ids under its own. Default: none.
    [[nodiscard]] virtual std::vector<AutomationPart> automationParts() const;

    /// Whether `position`, which is inside bounds(), is part of this widget's hit shape
    /// (SPEC-0040). Default: whether it is inside contentBounds(). Override for non-rectangular
    /// widgets, or return false to let points through to whatever is behind (children are still
    /// tested first).
    [[nodiscard]] virtual bool hitTest(foundation::Point position) const;

    /// Whether this widget takes `position`, which is inside bounds(), ahead of its children
    /// (SPEC-0040 rule 3a), e.g. a splitter's grab area that overlaps the edges of its panes.
    /// Default: false.
    [[nodiscard]] virtual bool hitTestBeforeChildren(foundation::Point position) const;

private:
    /// How this widget's coordinates become those of the window: times `scale`, plus `offset`.
    struct Placement {
        float scale = 1.0F;
        foundation::Point offset;
    };

    [[nodiscard]] Placement placement() const;
    /// What is at `point` around this widget, in its own coordinates.
    [[nodiscard]] foundation::Point unscaled(foundation::Point point) const;
    /// bounds() as they show around this widget.
    [[nodiscard]] foundation::Rect shownBounds() const;
    /// paintTree for a widget of which only what is in `visible` can show.
    void paintWithin(render::DrawList& target, Rect visible) const;
    /// The same without its opacity and scale, clipped to `clip`.
    void paintOwn(render::DrawList& target, Rect visible, Rect clip) const;
    /// Non-template part of insertChild. Precondition: `child` is not null.
    void insertOwned(std::size_t index, std::unique_ptr<Widget> child);
    /// Calls enabledChanged() on this widget and on every descendant that is not disabled itself or
    /// through a widget in between.
    void announceEnabled();
    /// The snapshot of this subtree (SPEC-0039). `parentId` is empty for the snapshot's root;
    /// `index` is this widget's position among its siblings; `repeats` is how many earlier siblings
    /// have the same explicit segment.
    /// findWidgetAt without the thread check (rules 2-4 of SPEC-0040).
    [[nodiscard]] Widget* findWidgetAtUnchecked(foundation::Point around);
    /// The same, with `within` in place of the bounds for this widget alone.
    [[nodiscard]] Widget* findWidgetAtIn(foundation::Point around, foundation::Rect within);
    [[nodiscard]] AutomationNode snapshotAs(std::string_view parentId, std::size_t index,
                                            std::size_t repeats) const;
    /// The node of `part`, one of this widget's, under `parentId`; disabled or hidden with `owner`.
    [[nodiscard]] AutomationNode partNode(AutomationPart part, std::string_view parentId,
                                          const AutomationState& owner) const;

    UiContext* m_context;
    WidgetHandle m_handle;
    Widget* m_parent = nullptr;
    std::vector<std::unique_ptr<Widget>> m_children;
    /// The explicit automation id segment, if one was set.
    std::optional<std::string> m_automationSegment;
    std::string m_tooltip;
    float m_opacity = 1.0F;
    float m_renderScale = 1.0F;
    std::optional<PopupRequest> m_popupRequest;
    bool m_inPopupWindow = false;
    bool m_screenshotHidden = false;
    bool m_focusable = false;
    bool m_enabled = true;
    Visibility m_visibility = Visibility::Visible;
};

} // namespace coil::core
