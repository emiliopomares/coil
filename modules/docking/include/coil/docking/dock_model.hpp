#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/window_system.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace coil::docking {

/// Identifies a panel in a DockModel. Ids start at 1 and are never reused (SPEC-0053).
struct PanelId {
    std::uint32_t value = 0;

    friend constexpr auto operator<=>(PanelId, PanelId) = default;
};

/// Identifies a tab stack in a DockModel. Ids start at 1 and are never reused.
struct StackId {
    std::uint32_t value = 0;

    friend constexpr auto operator<=>(StackId, StackId) = default;
};

/// A rectangle on the desktop, in the units of platform::WindowSize.
struct ScreenRect {
    platform::ScreenPoint origin;
    platform::WindowSize size;

    friend constexpr bool operator==(ScreenRect, ScreenRect) = default;
};

/// Something shown in a tab: its id and the title on its tab.
struct Panel {
    PanelId id;
    std::string title;
};

/// Panels shown as tabs, one at a time.
struct TabStack {
    StackId id;
    std::vector<PanelId> panels; ///< In tab order.
    std::size_t active = 0;      ///< Index into panels of the one shown; 0 when empty.
    /// Where a torn-off stack's window is; nullopt for a stack docked in a window's layout.
    std::optional<ScreenRect> floating;
};

/// Which panels exist and how they are grouped into tab stacks, as plain data (ADR-0012,
/// SPEC-0053). Every operation checks its arguments first and changes nothing when it fails.
/// A floating stack that loses its last panel is removed; a docked stack may be empty.
class DockModel {
public:
    /// Adds an empty docked stack.
    [[nodiscard]] StackId addStack();

    /// Appends a panel titled `title` to `stack`. It becomes active only if the stack was empty.
    /// NotFound for an unknown stack.
    [[nodiscard]] foundation::Expected<PanelId> addPanel(StackId stack, std::string title);

    /// Makes `panel` the one its stack shows. NotFound for an unknown panel.
    [[nodiscard]] foundation::Expected<void> activate(PanelId panel);

    /// Takes `panel` out of its stack and inserts it into `to` at `index`, counted after the
    /// removal (so moving within one stack reorders it). The panel becomes active in `to`. NotFound
    /// for an unknown panel or stack; InvalidArgument if `index` is past the end.
    [[nodiscard]] foundation::Expected<void> move(PanelId panel, StackId to, std::size_t index);

    /// Takes `panel` out of its stack into a new floating stack at `rect`, and returns that stack.
    /// NotFound for an unknown panel; InvalidArgument if it is the only panel of a floating stack
    /// (there is nothing to tear off: move the window instead).
    [[nodiscard]] foundation::Expected<StackId> detach(PanelId panel, ScreenRect rect);

    /// Removes `panel`. NotFound for an unknown panel.
    [[nodiscard]] foundation::Expected<void> close(PanelId panel);

    /// Records that floating `stack`'s window is now at `rect`. NotFound for an unknown stack;
    /// InvalidArgument for a docked one.
    [[nodiscard]] foundation::Expected<void> setFloatingRect(StackId stack, ScreenRect rect);

    /// The stack with `id`, or nullptr. Valid until the next change.
    [[nodiscard]] const TabStack* stack(StackId id) const noexcept;
    /// The stack holding `panel`, or nullopt for an unknown panel.
    [[nodiscard]] std::optional<StackId> stackOf(PanelId panel) const noexcept;
    /// The panel with `id`, or nullptr. Valid until the next change.
    [[nodiscard]] const Panel* panel(PanelId id) const noexcept;
    /// The active panel of `stack`, or nullopt if it is empty or unknown.
    [[nodiscard]] std::optional<PanelId> activePanel(StackId stack) const noexcept;

    /// Every stack, in creation order.
    [[nodiscard]] std::span<const TabStack> stacks() const noexcept { return m_stacks; }

    /// Every panel, in creation order.
    [[nodiscard]] std::span<const Panel> panels() const noexcept { return m_panels; }

private:
    [[nodiscard]] TabStack* findStack(StackId id) noexcept;
    /// The stack holding `panel` and its index there, or nullptr.
    [[nodiscard]] TabStack* holderOf(PanelId panel, std::size_t& index) noexcept;
    /// Takes the panel at `index` out of `stack`, keeping `active` on a valid tab, and removes the
    /// stack if it is floating and now empty. `stack` is invalid afterwards.
    void removeAt(TabStack& stack, std::size_t index);

    std::vector<TabStack> m_stacks;
    std::vector<Panel> m_panels;
    std::uint32_t m_nextStack = 1;
    std::uint32_t m_nextPanel = 1;
};

} // namespace coil::docking
