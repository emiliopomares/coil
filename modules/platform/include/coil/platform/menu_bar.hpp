#pragma once

#include <coil/platform/input_source.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace coil::platform {

/// Identifies what a menu entry does; the application chooses the values.
struct MenuCommand {
    std::uint32_t value = 0;

    friend constexpr bool operator==(MenuCommand, MenuCommand) = default;
};

/// A key with an exact set of modifiers, e.g. Shift+Command+Z.
struct Shortcut {
    Key key = Key::A;
    KeyModifiers modifiers;

    friend constexpr bool operator==(const Shortcut&, const Shortcut&) = default;
};

/// One line of a menu.
struct MenuEntry {
    MenuCommand command;
    std::string label;
    /// Shown beside the label. The menu bar does not act on it: see MenuBar.
    std::optional<Shortcut> shortcut;
    bool enabled = true;
    bool checked = false;
    /// Draws a line above the entry, to group the entries.
    bool separatorAbove = false;

    friend bool operator==(const MenuEntry&, const MenuEntry&) = default;
};

/// One menu of the bar, e.g. "File".
struct Menu {
    std::string title;
    std::vector<MenuEntry> entries;

    friend bool operator==(const Menu&, const Menu&) = default;
};

/// Port: the operating system's own menu bar, outside Coil's windows (ADR-0021). For platforms
/// without one there is a bar inside the window, widgets::MenuStrip. Used from the UI thread.
///
/// Choosing an entry ends a wait for events and shows up in pollChosen(). Pressing an entry's
/// shortcut does neither: it arrives as a KeyPressed, as on platforms without a menu bar, and the
/// application runs commandFor() on it.
class MenuBar {
public:
    virtual ~MenuBar() = 0;

    MenuBar(const MenuBar&) = delete;
    MenuBar& operator=(const MenuBar&) = delete;
    MenuBar(MenuBar&&) = delete;
    MenuBar& operator=(MenuBar&&) = delete;

    /// Shows `menus`, in order, replacing those set before. Menus that the platform adds itself
    /// stay; a menu with the title of one of them (macOS: "Window") has its entries put first in
    /// it. Cheap when nothing changed, so it may be called before every frame.
    virtual void setMenus(std::vector<Menu> menus) = 0;

    /// The commands of the entries chosen since the previous call, in order, each once.
    [[nodiscard]] virtual std::vector<MenuCommand> pollChosen() = 0;

protected:
    MenuBar() = default;
};

/// The command of the first enabled entry whose shortcut is exactly the key and modifiers of
/// `press`, if any.
[[nodiscard]] std::optional<MenuCommand> commandFor(std::span<const Menu> menus,
                                                    const KeyPressed& press);

/// The modifier this platform uses for menu shortcuts: Super (Command) on macOS, Control elsewhere.
[[nodiscard]] KeyModifiers commandModifier() noexcept;

/// How shortcuts are written.
enum class ShortcutStyle : std::uint8_t {
    Symbols, ///< As on macOS: "⇧⌘Z".
    Words,   ///< As on other platforms: "Ctrl+Shift+Z".
};

/// This platform's style.
[[nodiscard]] ShortcutStyle shortcutStyle() noexcept;

/// `shortcut` as text (UTF-8), for tooltips and menus that Coil draws.
[[nodiscard]] std::string shortcutText(const Shortcut& shortcut,
                                       ShortcutStyle style = shortcutStyle());

} // namespace coil::platform
