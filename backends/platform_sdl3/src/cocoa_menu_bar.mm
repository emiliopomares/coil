// The macOS menu bar (ADR-0021): the one part of the adapter that SDL has no API for.
#include "cocoa_menu_bar.hpp"

#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>

#import <AppKit/AppKit.h>

#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

/// The target of our menu items: says which are enabled, and passes each choice on.
@interface CoilMenuTarget : NSObject
@property(nonatomic) void (*wake)();
- (std::vector<coil::platform::MenuCommand>&)chosen;
- (void)choose:(NSMenuItem*)item;
@end

@implementation CoilMenuTarget {
    std::vector<coil::platform::MenuCommand> _chosen;
}

- (std::vector<coil::platform::MenuCommand>&)chosen {
    return _chosen;
}

- (BOOL)validateMenuItem:(NSMenuItem*)item {
    return [item.representedObject boolValue]; // AppKit asks before it shows or runs an item.
}

- (void)choose:(NSMenuItem*)item {
    // AppKit also comes here for the item's shortcut, but that key press reaches the application as
    // a KeyPressed too, like any other: only the key press counts (MenuBar's contract).
    constexpr NSEventModifierFlags kModifiers =
        NSEventModifierFlagCommand | NSEventModifierFlagShift | NSEventModifierFlagOption |
        NSEventModifierFlagControl;
    NSEvent* const event = NSApp.currentEvent;
    if (event.type == NSEventTypeKeyDown && item.keyEquivalent.length > 0 &&
        (event.modifierFlags & kModifiers) == item.keyEquivalentModifierMask &&
        (item.keyEquivalentModifierMask != 0 ||
         [event.charactersIgnoringModifiers isEqualToString:item.keyEquivalent])) {
        return;
    }
    _chosen.push_back({.value = static_cast<std::uint32_t>(item.tag)});
    self.wake();
}
@end

namespace coil::platform_sdl3 {

namespace {

NSString* toNs(const std::string& text) {
    NSString* const converted = [NSString stringWithUTF8String:text.c_str()];
    return converted != nil ? converted : @"?"; // Not valid UTF-8.
}

NSString* ofCharacter(unichar character) {
    return [NSString stringWithCharacters:&character length:1];
}

/// The key equivalent for `key`; empty for keys that cannot be one.
NSString* keyEquivalent(platform::Key key) {
    using platform::Key;
    if (key >= Key::A && key <= Key::Z) {
        return ofCharacter(static_cast<unichar>(u'a' + std::to_underlying(key)));
    }
    if (key >= Key::Digit0 && key <= Key::Digit9) {
        return ofCharacter(static_cast<unichar>(u'0' + std::to_underlying(key) -
                                                std::to_underlying(Key::Digit0)));
    }
    if (key >= Key::F1 && key <= Key::F12) {
        return ofCharacter(static_cast<unichar>(NSF1FunctionKey + std::to_underlying(key) -
                                                std::to_underlying(Key::F1)));
    }
    switch (key) {
    case Key::Enter:
        return @"\r";
    case Key::Escape:
        return @"\x1b";
    case Key::Backspace:
        return @"\b";
    case Key::Tab:
        return @"\t";
    case Key::Space:
        return @" ";
    case Key::Left:
        return ofCharacter(NSLeftArrowFunctionKey);
    case Key::Right:
        return ofCharacter(NSRightArrowFunctionKey);
    case Key::Up:
        return ofCharacter(NSUpArrowFunctionKey);
    case Key::Down:
        return ofCharacter(NSDownArrowFunctionKey);
    case Key::Home:
        return ofCharacter(NSHomeFunctionKey);
    case Key::End:
        return ofCharacter(NSEndFunctionKey);
    case Key::PageUp:
        return ofCharacter(NSPageUpFunctionKey);
    case Key::PageDown:
        return ofCharacter(NSPageDownFunctionKey);
    case Key::Delete:
        return ofCharacter(NSDeleteFunctionKey);
    default:
        return @"";
    }
}

NSEventModifierFlags modifierMask(platform::KeyModifiers modifiers) {
    return (modifiers.super ? NSEventModifierFlagCommand : 0U) |
           (modifiers.shift ? NSEventModifierFlagShift : 0U) |
           (modifiers.alt ? NSEventModifierFlagOption : 0U) |
           (modifiers.control ? NSEventModifierFlagControl : 0U);
}

class CocoaMenuBar final : public platform::MenuBar {
public:
    explicit CocoaMenuBar(void (*wake)())
        : m_target{[[CoilMenuTarget alloc] init]}
        , m_items{[NSMutableArray array]} {
        m_target.wake = wake;
    }

    ~CocoaMenuBar() override { removeItems(); }

    CocoaMenuBar(const CocoaMenuBar&) = delete;
    CocoaMenuBar& operator=(const CocoaMenuBar&) = delete;
    CocoaMenuBar(CocoaMenuBar&&) = delete;
    CocoaMenuBar& operator=(CocoaMenuBar&&) = delete;

    void setMenus(std::vector<platform::Menu> menus) override {
        if (menus == m_menus) {
            return;
        }
        m_menus = std::move(menus);
        removeItems();
        NSMenu* const bar = NSApp.mainMenu;
        NSInteger place = bar.numberOfItems > 0 ? 1 : 0; // After the application menu.
        for (const platform::Menu& menu : m_menus) {
            NSMenu* const window = NSApp.windowsMenu;
            if (window != nil && [window.title isEqualToString:toNs(menu.title)]) {
                fill(window, menu);
                if (window.numberOfItems > countRows(menu)) {
                    insert([NSMenuItem separatorItem], window, countRows(menu));
                }
                continue;
            }
            NSMenu* const submenu = [[NSMenu alloc] initWithTitle:toNs(menu.title)];
            fill(submenu, menu);
            NSMenuItem* const item = [[NSMenuItem alloc] initWithTitle:toNs(menu.title)
                                                                action:nil
                                                         keyEquivalent:@""];
            item.submenu = submenu;
            insert(item, bar, place++);
        }
    }

    [[nodiscard]] std::vector<platform::MenuCommand> pollChosen() override {
        return std::exchange([m_target chosen], {});
    }

private:
    /// How many rows `menu` takes, its separators included.
    [[nodiscard]] static NSInteger countRows(const platform::Menu& menu) {
        NSInteger rows = std::ssize(menu.entries);
        for (const platform::MenuEntry& entry : menu.entries) {
            rows += entry.separatorAbove ? 1 : 0;
        }
        return rows;
    }

    /// Puts `menu`'s entries at the top of `into`.
    void fill(NSMenu* into, const platform::Menu& menu) {
        NSInteger row = 0;
        for (const platform::MenuEntry& entry : menu.entries) {
            if (entry.separatorAbove) {
                insert([NSMenuItem separatorItem], into, row++);
            }
            const platform::Shortcut shortcut = entry.shortcut.value_or(platform::Shortcut{});
            NSMenuItem* const item = [[NSMenuItem alloc]
                initWithTitle:toNs(entry.label)
                       action:@selector(choose:)
                keyEquivalent:entry.shortcut ? keyEquivalent(shortcut.key) : @""];
            item.keyEquivalentModifierMask = modifierMask(shortcut.modifiers);
            item.target = m_target;
            item.tag = static_cast<NSInteger>(entry.command.value);
            item.representedObject = [NSNumber numberWithBool:entry.enabled];
            item.state = entry.checked ? NSControlStateValueOn : NSControlStateValueOff;
            insert(item, into, row++);
        }
    }

    void insert(NSMenuItem* item, NSMenu* into, NSInteger at) {
        [into insertItem:item atIndex:at];
        [m_items addObject:item];
    }

    /// Takes every item we inserted out of its menu.
    void removeItems() {
        for (NSMenuItem* const item in m_items) {
            [item.menu removeItem:item];
        }
        [m_items removeAllObjects];
    }

    CoilMenuTarget* m_target;
    NSMutableArray<NSMenuItem*>* m_items;
    std::vector<platform::Menu> m_menus;
};

} // namespace

std::unique_ptr<platform::MenuBar> createCocoaMenuBar(void (*wake)()) {
    return std::make_unique<CocoaMenuBar>(wake);
}

} // namespace coil::platform_sdl3
