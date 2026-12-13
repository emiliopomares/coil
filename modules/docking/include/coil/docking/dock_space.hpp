#pragma once

#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/docking/dock_model.hpp>
#include <coil/docking/tab_stack_view.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coil::docking {

/// Opens and closes the OS windows that torn-off tab stacks live in (SPEC-0053). Implemented by
/// the app, which owns the windows, their renderers and their UiWindows.
class FloatingWindows {
public:
    FloatingWindows() = default;
    virtual ~FloatingWindows() = default;
    FloatingWindows(const FloatingWindows&) = delete;
    FloatingWindows& operator=(const FloatingWindows&) = delete;
    FloatingWindows(FloatingWindows&&) = delete;
    FloatingWindows& operator=(FloatingWindows&&) = delete;

    /// Opens a window whose content top-left is at `rect.origin`, of `rect.size`, with `view` as
    /// its whole content, and returns its id.
    [[nodiscard]] virtual foundation::Expected<platform::WindowId>
    open(ScreenRect rect, std::unique_ptr<core::Widget> view) = 0;

    /// Closes `window` and destroys its widgets. May be called while that window is handling an
    /// intent (the tab that emptied it was dragged out of it): implementations must then wait
    /// until the intent has been handled.
    [[nodiscard]] virtual foundation::Expected<void> close(platform::WindowId window) = 0;
};

/// A context-menu request on a tab bar (an OpenContextMenu there), for the app to show a menu.
struct TabMenuRequest {
    std::optional<PanelId> panel; ///< The tab under the pointer; nullopt beside the tabs.
    StackId stack;                ///< The stack whose bar it was.
    platform::WindowId window;    ///< The window showing that stack.
    foundation::Point position;   ///< In that window's root coordinates.
    friend bool operator==(const TabMenuRequest&, const TabMenuRequest&) = default;
};

/// The size of a torn-off window when the stack it came from is smaller.
inline constexpr platform::WindowSize kMinFloatingSize{.width = 240, .height = 160};

/// Panels in tab stacks across windows (ADR-0012, SPEC-0053): owns the DockModel and the panels'
/// widgets, and keeps every stack's TabStackView showing what the model says. A tab dragged onto
/// any tab bar, in any window, moves there; one dropped outside every window opens in a window
/// of its own through FloatingWindows. Must outlive every view it made. UI thread only.
class DockSpace {
public:
    /// One line per change, e.g. "tab torn off: Console".
    using Report = std::function<void(std::string)>;

    /// Titles are measured with `shaper`, `font` and `fontSize`. Borrows `shaper`, `windows` and
    /// `floating`, which must outlive it. Fails as render::measureText does.
    [[nodiscard]] static foundation::Expected<std::unique_ptr<DockSpace>>
    create(core::UiContext& context, const render::TextShaper& shaper, render::FontId font,
           float fontSize, platform::WindowSystem& windows, FloatingWindows& floating);

    DockSpace(core::UiContext& context, const render::TextShaper& shaper, render::FontId font,
              float fontSize, platform::WindowSystem& windows, FloatingWindows& floating,
              render::MeasuredText emptyText);

    DockSpace(const DockSpace&) = delete;
    DockSpace& operator=(const DockSpace&) = delete;
    DockSpace(DockSpace&&) = delete;
    DockSpace& operator=(DockSpace&&) = delete;
    ~DockSpace() = default;

    /// A docked stack and the view showing it, which the caller places in `window`'s tree.
    struct Docked {
        StackId stack;
        std::unique_ptr<TabStackView> view;
    };

    /// Adds an empty docked stack shown in `window`.
    [[nodiscard]] Docked addStack(platform::WindowId window);

    /// Appends a panel titled `title`, showing `content`, to `stack`. Fails with NotFound for an
    /// unknown stack, or as render::measureText does. Precondition: `content` is not null.
    [[nodiscard]] foundation::Expected<PanelId> addPanel(StackId stack, std::string title,
                                                         std::unique_ptr<core::Widget> content);

    /// Shows `panel` in its stack. NotFound for an unknown panel.
    [[nodiscard]] foundation::Expected<void> activate(PanelId panel);

    /// Moves `panel` into `to` at `index`, as DockModel::move. A floating stack left empty has its
    /// window closed.
    [[nodiscard]] foundation::Expected<void> move(PanelId panel, StackId to, std::size_t index);

    /// Tears `panel` off into a new window whose content top-left is at `origin`, sized like the
    /// stack it leaves. Fails as DockModel::detach or FloatingWindows::open do; if the window
    /// cannot be opened, the panel goes back where it was.
    [[nodiscard]] foundation::Expected<StackId> tearOff(PanelId panel,
                                                        platform::ScreenPoint origin);

    /// Moves every panel of `from` to the end of `to`, e.g. when the user closes a floating
    /// window. NotFound for an unknown stack.
    [[nodiscard]] foundation::Expected<void> dockAll(StackId from, StackId to);

    /// Removes `panel` and gives back its widget, e.g. for the app to keep it and add it again
    /// later (as a new panel). Its stack shows another of its panels; a floating stack left empty
    /// has its window closed. NotFound for an unknown panel.
    [[nodiscard]] foundation::Expected<std::unique_ptr<core::Widget>> close(PanelId panel);

    /// Called for a context-menu request on any tab bar, inside the view's event handling (so it
    /// must not destroy that view: defer it). Without one, requests go on to the views' ancestors.
    void setOnTabMenu(std::function<void(const TabMenuRequest&)> onTabMenu) {
        m_onTabMenu = std::move(onTabMenu);
    }

    /// For TabStackView: passes `request` on; false if nothing is set to receive it.
    [[nodiscard]] bool requestTabMenu(const TabMenuRequest& request) const;

    /// Reports each change to `report` (nothing by default).
    void setOnChange(Report report) { m_report = std::move(report); }

    [[nodiscard]] const DockModel& model() const noexcept { return m_model; }

    /// The window showing `stack`, or nullopt for an unknown stack.
    [[nodiscard]] std::optional<platform::WindowId> windowOf(StackId stack) const noexcept;
    /// The floating stack shown in `window`, if any.
    [[nodiscard]] std::optional<StackId> floatingIn(platform::WindowId window) const noexcept;
    /// `panel`'s widget, wherever it is, or nullptr. Valid only for the current call.
    [[nodiscard]] core::Widget* content(PanelId panel) const;
    /// `panel`'s measured title, or nullptr for an unknown panel.
    [[nodiscard]] const render::MeasuredText* titleText(PanelId panel) const noexcept;

    /// The text an empty stack shows.
    [[nodiscard]] const render::MeasuredText& emptyText() const noexcept { return m_emptyText; }

    /// A tab being dragged.
    struct Drag {
        PanelId panel;
        StackId from;
        platform::WindowId window;  ///< The window the drag started in.
        foundation::Point position; ///< The pointer, in that window's root coordinates.
        foundation::Point grab;     ///< The pointer relative to the dragged tab's top-left.
        /// Where a release would put the tab: a stack and an index there, if over a tab bar.
        std::optional<StackId> target;
        std::size_t index = 0;
    };

    /// For TabStackView: the drag in progress, if any.
    [[nodiscard]] const std::optional<Drag>& drag() const noexcept { return m_drag; }

    /// For TabStackView: `panel`'s tab, grabbed at `grab` from its top-left, started moving.
    void beginDrag(PanelId panel, platform::WindowId window, foundation::Point position,
                   foundation::Point grab);
    /// For TabStackView: the pointer moved to `position` (root coordinates of the drag's window).
    void updateDrag(foundation::Point position);
    /// For TabStackView: the tab was released at `position`; docks, tears off or does nothing.
    void endDrag(foundation::Point position);

private:
    struct PanelSlot {
        PanelId panel;
        render::MeasuredText title;
        std::unique_ptr<core::Widget> parked; ///< Null while a view shows it.
        core::WidgetHandle handle;            ///< The widget, wherever it is.
    };

    struct StackSlot {
        StackId stack;
        platform::WindowId window;
        core::WidgetHandle view;
    };

    [[nodiscard]] PanelSlot* panelSlot(PanelId panel) noexcept;
    [[nodiscard]] const StackSlot* stackSlot(StackId stack) const noexcept;
    [[nodiscard]] TabStackView* view(StackId stack) const;
    /// Gives every view the panel its stack shows now, and closes the windows of floating stacks
    /// the model no longer has.
    void sync();

    /// Where a tab could be dropped: a stack and the index there.
    struct Target {
        StackId stack;
        std::size_t index = 0;
    };

    /// Where `dragged` released at `screen` would go: the tab bar under it and the index there.
    [[nodiscard]] std::optional<Target> findTarget(platform::ScreenPoint screen,
                                                   PanelId dragged) const;
    /// `position` in `window`'s root coordinates, on the desktop; nullopt if unknown.
    [[nodiscard]] std::optional<platform::ScreenPoint> toScreen(platform::WindowId window,
                                                                foundation::Point position) const;
    /// Whether `screen` is inside any window showing a stack.
    [[nodiscard]] bool overAnyWindow(platform::ScreenPoint screen) const;
    void report(std::string line) const;
    [[nodiscard]] std::string titleOf(PanelId panel) const;
    void invalidateViews() const;

    core::UiContext* m_context;
    const render::TextShaper* m_shaper;
    render::FontId m_font;
    float m_fontSize;
    platform::WindowSystem* m_windows;
    FloatingWindows* m_floating;
    render::MeasuredText m_emptyText;
    DockModel m_model;
    std::vector<PanelSlot> m_panels;
    std::vector<StackSlot> m_stacks;
    std::optional<Drag> m_drag;
    Report m_report;
    std::function<void(const TabMenuRequest&)> m_onTabMenu;
};

} // namespace coil::docking
