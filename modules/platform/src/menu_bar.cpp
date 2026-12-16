#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace coil::platform {

namespace {

/// The name of `key` that both styles share.
[[nodiscard]] std::string_view keyName(Key key) {
    // In the order of Key.
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"A",     "B",    "C",    "D",     "E",   "F",         "G",         "H",      "I",
         "J",     "K",    "L",    "M",     "N",   "O",         "P",         "Q",      "R",
         "S",     "T",    "U",    "V",     "W",   "X",         "Y",         "Z",      "0",
         "1",     "2",    "3",    "4",     "5",   "6",         "7",         "8",      "9",
         "F1",    "F2",   "F3",   "F4",    "F5",  "F6",        "F7",        "F8",     "F9",
         "F10",   "F11",  "F12",  "Enter", "Esc", "Backspace", "Tab",       "Space",  "Left",
         "Right", "Up",   "Down", "Home",  "End", "Page Up",   "Page Down", "Insert", "Delete",
         "Shift", "Ctrl", "Alt",  "Super"});
    static_assert(static_cast<std::size_t>(Key::Super) + 1 == kNames.size());
    return kNames.at(static_cast<std::size_t>(key));
}

/// macOS writes these keys as symbols; empty for the others.
[[nodiscard]] std::string_view keySymbol(Key key) {
    switch (key) {
    case Key::Enter:
        return "↩";
    case Key::Escape:
        return "⎋";
    case Key::Backspace:
        return "⌫";
    case Key::Delete:
        return "⌦";
    case Key::Tab:
        return "⇥";
    case Key::Left:
        return "←";
    case Key::Right:
        return "→";
    case Key::Up:
        return "↑";
    case Key::Down:
        return "↓";
    default:
        return {};
    }
}

/// Whether menus follow macOS conventions.
[[nodiscard]] constexpr bool macConventions() noexcept {
#ifdef __APPLE__
    return true;
#else
    return false;
#endif
}

} // namespace

MenuBar::~MenuBar() = default;

std::optional<MenuCommand> commandFor(std::span<const Menu> menus, const KeyPressed& press) {
    const Shortcut pressed{.key = press.key, .modifiers = press.modifiers};
    for (const Menu& menu : menus) {
        for (const MenuEntry& entry : menu.entries) {
            if (entry.enabled && entry.shortcut == pressed) {
                return entry.command;
            }
        }
    }
    return std::nullopt;
}

KeyModifiers commandModifier() noexcept {
    return macConventions() ? KeyModifiers{.super = true} : KeyModifiers{.control = true};
}

ShortcutStyle shortcutStyle() noexcept {
    return macConventions() ? ShortcutStyle::Symbols : ShortcutStyle::Words;
}

std::string shortcutText(const Shortcut& shortcut, ShortcutStyle style) {
    const KeyModifiers held = shortcut.modifiers;
    const bool symbols = style == ShortcutStyle::Symbols;
    std::string text;
    const auto add = [&](bool isHeld, std::string_view symbol, std::string_view word) {
        if (isHeld) {
            text += symbols ? symbol : word;
        }
    };
    // Each platform's usual order.
    add(held.control, "⌃", "Ctrl+");
    add(held.alt, "⌥", "Alt+");
    add(held.shift, "⇧", "Shift+");
    add(held.super, "⌘", "Super+");
    const std::string_view symbol = symbols ? keySymbol(shortcut.key) : std::string_view{};
    text += symbol.empty() ? keyName(shortcut.key) : symbol;
    return text;
}

} // namespace coil::platform
