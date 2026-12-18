#include <coil/core/input_mapper.hpp>
#include <coil/core/intent.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>

#include <gtest/gtest.h>

#include <array>
#include <optional>
#include <ostream>
#include <utility>
#include <variant>
#include <vector>

namespace coil::core {
inline namespace {

// Readable failure messages (test-only; GoogleTest uses operator<<).
std::ostream& operator<<(std::ostream& os, const Intent& intent) {
    return os << "Intent{index " << intent.index() << ", window "
              << std::visit([](const auto& alternative) { return alternative.window.value; },
                            intent)
              << "}";
}

} // namespace
} // namespace coil::core

namespace {

using coil::Point;
using coil::core::Activate;
using coil::core::Bindings;
using coil::core::Cancel;
using coil::core::InputMapper;
using coil::core::Intent;
using coil::core::IntentAction;
using coil::core::KeyChord;
using coil::core::Navigate;
using coil::core::NavigationDirection;
using coil::platform::Key;
using coil::platform::KeyModifiers;
using coil::platform::KeyPressed;
using coil::platform::KeyReleased;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::WindowId;

constexpr WindowId kWindow{.value = 7};
constexpr KeyModifiers kShift{.shift = true};

KeyPressed press(Key key, KeyModifiers modifiers = {}, bool repeat = false) {
    return KeyPressed{.window = kWindow, .key = key, .modifiers = modifiers, .repeat = repeat};
}

/// SPEC-0028 rule 2, written out: each default chord and the intent it gives.
const std::array<std::pair<KeyChord, Intent>, 8> kDefaults{{
    {KeyChord{.key = Key::Enter}, Activate{.window = kWindow}},
    {KeyChord{.key = Key::Space}, Activate{.window = kWindow, .typed = true}},
    {KeyChord{.key = Key::Escape}, Cancel{.window = kWindow}},
    {KeyChord{.key = Key::Tab},
     Navigate{.window = kWindow, .direction = NavigationDirection::Next}},
    {KeyChord{.key = Key::Tab, .modifiers = kShift},
     Navigate{.window = kWindow, .direction = NavigationDirection::Previous}},
    {KeyChord{.key = Key::Up}, Navigate{.window = kWindow, .direction = NavigationDirection::Up}},
    {KeyChord{.key = Key::Down},
     Navigate{.window = kWindow, .direction = NavigationDirection::Down}},
    {KeyChord{.key = Key::Left},
     Navigate{.window = kWindow, .direction = NavigationDirection::Left}},
}};

TEST(InputMapper, AC1_DefaultKeyBindings) {
    const InputMapper mapper;
    for (const auto& [chord, intent] : kDefaults) {
        EXPECT_EQ(mapper.map(press(chord.key, chord.modifiers)), std::vector<Intent>{intent})
            << "key " << static_cast<int>(chord.key);
    }
    EXPECT_EQ(mapper.map(press(Key::Right)),
              (std::vector<Intent>{
                  Navigate{.window = kWindow, .direction = NavigationDirection::Right}}));
}

TEST(InputMapper, AC2_ExactChordsAndReleases) {
    const InputMapper mapper;
    // Control: the plain chord is bound, so the absences below are rejections, not a dead mapper.
    ASSERT_EQ(mapper.map(press(Key::Enter)), std::vector<Intent>{Activate{.window = kWindow}});
    EXPECT_EQ(mapper.map(press(Key::Enter, KeyModifiers{.control = true})), std::vector<Intent>{});
    EXPECT_EQ(mapper.map(press(Key::Escape, kShift)), std::vector<Intent>{});
    EXPECT_EQ(mapper.map(press(Key::A)), std::vector<Intent>{});
    for (const Key key : {Key::Enter, Key::Tab}) {
        EXPECT_EQ(mapper.map(KeyReleased{.window = kWindow, .key = key}), std::vector<Intent>{});
    }
}

TEST(InputMapper, AC3_OnlyNavigationRepeats) {
    const InputMapper mapper;
    EXPECT_EQ(
        mapper.map(press(Key::Down, {}, true)),
        (std::vector<Intent>{Navigate{.window = kWindow, .direction = NavigationDirection::Down}}));
    EXPECT_EQ(
        mapper.map(press(Key::Tab, {}, true)),
        (std::vector<Intent>{Navigate{.window = kWindow, .direction = NavigationDirection::Next}}));
    for (const Key key : {Key::Enter, Key::Space, Key::Escape}) {
        EXPECT_EQ(mapper.map(press(key, {}, true)), std::vector<Intent>{})
            << "key " << static_cast<int>(key);
    }
}

TEST(InputMapper, AC4_PointerAndScroll) {
    const InputMapper mapper;
    constexpr PointerId kMouse{.value = 3};
    constexpr Point kAt{.x = 3.0F, .y = 4.0F};
    EXPECT_EQ(mapper.map(coil::platform::PointerMoved{
                  .window = kWindow, .pointer = kMouse, .position = kAt}),
              (std::vector<Intent>{
                  coil::core::PointerMove{.window = kWindow, .pointer = kMouse, .position = kAt}}));
    EXPECT_EQ(mapper.map(coil::platform::PointerPressed{.window = kWindow,
                                                        .pointer = kMouse,
                                                        .button = PointerButton::Secondary,
                                                        .position = kAt}),
              (std::vector<Intent>{coil::core::PointerDown{.window = kWindow,
                                                           .pointer = kMouse,
                                                           .button = PointerButton::Secondary,
                                                           .position = kAt}}));
    EXPECT_EQ(
        mapper.map(coil::platform::PointerReleased{.window = kWindow,
                                                   .pointer = kMouse,
                                                   .button = PointerButton::Secondary,
                                                   .position = kAt}),
        (std::vector<Intent>{coil::core::PointerUp{.window = kWindow,
                                                   .pointer = kMouse,
                                                   .button = PointerButton::Secondary,
                                                   .position = kAt},
                             coil::core::OpenContextMenu{.window = kWindow, .position = kAt}}));
    for (const PointerButton button :
         {PointerButton::Primary, PointerButton::Middle, PointerButton::Back}) {
        EXPECT_EQ(mapper.map(coil::platform::PointerReleased{
                      .window = kWindow, .pointer = kMouse, .button = button, .position = kAt}),
                  (std::vector<Intent>{coil::core::PointerUp{
                      .window = kWindow, .pointer = kMouse, .button = button, .position = kAt}}))
            << "only a secondary release asks for a context menu";
    }
    EXPECT_EQ(mapper.map(coil::platform::PointerScrolled{.window = kWindow,
                                                         .pointer = kMouse,
                                                         .position = kAt,
                                                         .deltaX = -1.5F,
                                                         .deltaY = 2.0F}),
              (std::vector<Intent>{coil::core::Scroll{
                  .window = kWindow, .position = kAt, .deltaX = -1.5F, .deltaY = 2.0F}}));
}

TEST(InputMapper, PointerDownKeepsModifiers) {
    const InputMapper mapper;
    constexpr PointerId kMouse{.value = 3};
    constexpr Point kAt{.x = 3.0F, .y = 4.0F};
    constexpr coil::platform::KeyModifiers kShiftAlt{.shift = true, .alt = true};
    const std::vector<Intent> expected{coil::core::PointerDown{
        .window = kWindow, .pointer = kMouse, .position = kAt, .modifiers = kShiftAlt}};
    EXPECT_EQ(mapper.map(coil::platform::PointerPressed{
                  .window = kWindow, .pointer = kMouse, .position = kAt, .modifiers = kShiftAlt}),
              expected);
}

TEST(InputMapper, PointerDownKeepsTheClickCount) {
    const std::vector<Intent> mapped =
        InputMapper{}.map(coil::platform::PointerPressed{.window = kWindow, .clicks = 2});
    EXPECT_EQ(mapped,
              (std::vector<Intent>{coil::core::PointerDown{.window = kWindow, .clicks = 2}}));
}

TEST(InputMapper, EditingKeysFollowThePlatform) {
    using coil::core::Edit;
    using coil::core::EditAction;
    using coil::platform::ShortcutStyle;
    constexpr KeyModifiers kControl{.control = true};
    constexpr KeyModifiers kCommand{.super = true};
    constexpr KeyModifiers kAlt{.alt = true};

    struct Case {
        Key key = Key::A;
        KeyModifiers mac;
        KeyModifiers other;
        EditAction action = EditAction::Copy;
    };

    const InputMapper mac{Bindings::defaults(ShortcutStyle::Symbols)};
    const InputMapper other{Bindings::defaults(ShortcutStyle::Words)};
    for (const Case& each : std::array{
             Case{.key = Key::Left,
                  .mac = kAlt,
                  .other = kControl,
                  .action = EditAction::MoveWordLeft},
             Case{.key = Key::Right,
                  .mac = {.shift = true, .alt = true},
                  .other = {.shift = true, .control = true},
                  .action = EditAction::SelectWordRight},
             Case{.key = Key::Left,
                  .mac = kShift,
                  .other = kShift,
                  .action = EditAction::SelectLeft},
             Case{.key = Key::End, .mac = {}, .other = {}, .action = EditAction::MoveLineEnd},
             Case{.key = Key::Backspace, .mac = {}, .other = {}, .action = EditAction::DeleteLeft},
             Case{.key = Key::Delete,
                  .mac = kAlt,
                  .other = kControl,
                  .action = EditAction::DeleteWordRight},
             Case{.key = Key::C, .mac = kCommand, .other = kControl, .action = EditAction::Copy},
             Case{.key = Key::Z,
                  .mac = {.shift = true, .super = true},
                  .other = {.shift = true, .control = true},
                  .action = EditAction::Redo}}) {
        const std::vector<Intent> expected{Edit{.window = kWindow, .action = each.action}};
        EXPECT_EQ(mac.map(press(each.key, each.mac)), expected);
        EXPECT_EQ(other.map(press(each.key, each.other, true)), expected) << "editing repeats";
    }
    EXPECT_EQ(mac.map(press(Key::C, kControl)), std::vector<Intent>{});
    EXPECT_EQ(other.map(press(Key::Left, kAlt)), std::vector<Intent>{});
}

TEST(Bindings, AChordHasOneActionOfEitherKind) {
    Bindings bindings;
    constexpr KeyChord kChord{.key = Key::F3};
    bindings.bind(kChord, coil::core::EditAction::Undo);
    bindings.bind(kChord, IntentAction::Cancel);
    EXPECT_EQ(bindings.findEdit(kChord), std::nullopt);
    bindings.bind(kChord, coil::core::EditAction::Undo);
    EXPECT_EQ(bindings.find(kChord), std::nullopt);
    EXPECT_EQ(bindings.findEdit(kChord), coil::core::EditAction::Undo);
    bindings.unbind(kChord);
    EXPECT_EQ(bindings, Bindings{});
}

TEST(InputMapper, AC5_Text) {
    const InputMapper mapper;
    EXPECT_EQ(mapper.map(coil::platform::TextEntered{.window = kWindow, .text = "\xC3\xA9"}),
              (std::vector<Intent>{coil::core::TextInput{.window = kWindow, .text = "\xC3\xA9"}}));
}

TEST(InputMapper, GamepadPressesGiveTheirButtonsActions) {
    InputMapper mapper;
    using coil::platform::GamepadButton;
    const auto press = [](GamepadButton button) {
        return coil::platform::GamepadPressed{.window = kWindow, .button = button};
    };
    EXPECT_EQ(mapper.map(press(GamepadButton::South)),
              (std::vector<Intent>{coil::core::Activate{.window = kWindow}}));
    EXPECT_EQ(mapper.map(press(GamepadButton::DPadDown)),
              (std::vector<Intent>{coil::core::Navigate{
                  .window = kWindow, .direction = coil::core::NavigationDirection::Down}}));
    EXPECT_EQ(mapper.map(press(GamepadButton::North)), std::vector<Intent>{}) << "not bound";
    EXPECT_EQ(mapper.map(coil::platform::GamepadReleased{.window = kWindow,
                                                         .button = GamepadButton::South}),
              std::vector<Intent>{});
    Bindings rebound = Bindings::defaults();
    rebound.bind(GamepadButton::North, IntentAction::Cancel);
    rebound.unbind(GamepadButton::South);
    mapper.setBindings(rebound);
    EXPECT_EQ(mapper.map(press(GamepadButton::North)),
              (std::vector<Intent>{coil::core::Cancel{.window = kWindow}}));
    EXPECT_EQ(mapper.map(press(GamepadButton::South)), std::vector<Intent>{});
}

TEST(InputMapper, PointersSayWhatDeviceTheyAreAndHowHardTheyPress) {
    const InputMapper mapper;
    using coil::platform::PointerKind;
    const std::vector<Intent> pressed = mapper.map(coil::platform::PointerPressed{
        .window = kWindow, .kind = PointerKind::Pen, .pressure = 0.25F});
    ASSERT_EQ(pressed.size(), 1U);
    const auto* down = std::get_if<coil::core::PointerDown>(&pressed.front());
    ASSERT_NE(down, nullptr);
    EXPECT_EQ(down->kind, PointerKind::Pen);
    EXPECT_EQ(down->pressure, 0.25F);
    const std::vector<Intent> moved = mapper.map(coil::platform::PointerMoved{
        .window = kWindow, .kind = PointerKind::Touch, .pressure = 0.5F});
    ASSERT_EQ(moved.size(), 1U);
    const auto* move = std::get_if<coil::core::PointerMove>(&moved.front());
    ASSERT_NE(move, nullptr);
    EXPECT_EQ(move->kind, PointerKind::Touch);
    EXPECT_EQ(move->pressure, 0.5F);
}

TEST(InputMapper, TextBeingComposedBecomesComposeText) {
    const InputMapper mapper;
    EXPECT_EQ(mapper.map(coil::platform::TextComposing{
                  .window = kWindow, .text = "ka", .cursor = 1, .selected = 1}),
              (std::vector<Intent>{coil::core::ComposeText{
                  .window = kWindow, .text = "ka", .cursor = 1, .selected = 1}}));
}

TEST(InputMapper, DroppedFilesBecomeDropFiles) {
    const InputMapper mapper;
    constexpr Point kAt{.x = 7.0F, .y = 9.0F};
    EXPECT_EQ(mapper.map(coil::platform::FilesDropped{
                  .window = kWindow, .position = kAt, .paths = {"/tmp/a.png", "b c.png"}}),
              (std::vector<Intent>{coil::core::DropFiles{
                  .window = kWindow, .position = kAt, .paths = {"/tmp/a.png", "b c.png"}}}));
    EXPECT_TRUE(
        mapper.map(coil::platform::FilesDropped{.window = kWindow, .position = kAt}).empty())
        << "a drop of nothing is not a drop";
}

TEST(InputMapper, AC6_Rebinding) {
    Bindings bindings = Bindings::defaults();
    bindings.bind(KeyChord{.key = Key::F2}, IntentAction::Activate);
    bindings.unbind(KeyChord{.key = Key::Space});
    bindings.bind(KeyChord{.key = Key::Enter}, IntentAction::Cancel);
    const Bindings before = bindings;
    bindings.unbind(KeyChord{.key = Key::F9});
    EXPECT_EQ(bindings, before) << "unbinding an unbound chord changed the bindings";

    InputMapper mapper{bindings};
    EXPECT_EQ(mapper.map(press(Key::F2)), std::vector<Intent>{Activate{.window = kWindow}});
    EXPECT_EQ(mapper.map(press(Key::Space)), std::vector<Intent>{});
    EXPECT_EQ(mapper.map(press(Key::Enter)), std::vector<Intent>{Cancel{.window = kWindow}});

    mapper.setBindings(Bindings{});
    EXPECT_EQ(mapper.bindings(), Bindings{});
    EXPECT_EQ(mapper.map(press(Key::Enter)), std::vector<Intent>{});
    EXPECT_EQ(mapper.map(press(Key::Tab)), std::vector<Intent>{});
    EXPECT_EQ(mapper.map(coil::platform::TextEntered{.window = kWindow, .text = "a"}),
              (std::vector<Intent>{coil::core::TextInput{.window = kWindow, .text = "a"}}));
    EXPECT_EQ(mapper.map(coil::platform::PointerMoved{.window = kWindow}).size(), 1U);
    EXPECT_EQ(mapper.map(coil::platform::PointerScrolled{.window = kWindow, .deltaY = 1.0F}).size(),
              1U);
}

TEST(Bindings, AC7_Defaults) {
    const Bindings defaults = Bindings::defaults();
    const std::array<std::pair<KeyChord, IntentAction>, 9> table{{
        {KeyChord{.key = Key::Enter}, IntentAction::Activate},
        {KeyChord{.key = Key::Space}, IntentAction::Activate},
        {KeyChord{.key = Key::Escape}, IntentAction::Cancel},
        {KeyChord{.key = Key::Tab}, IntentAction::NavigateNext},
        {KeyChord{.key = Key::Tab, .modifiers = kShift}, IntentAction::NavigatePrevious},
        {KeyChord{.key = Key::Up}, IntentAction::NavigateUp},
        {KeyChord{.key = Key::Down}, IntentAction::NavigateDown},
        {KeyChord{.key = Key::Left}, IntentAction::NavigateLeft},
        {KeyChord{.key = Key::Right}, IntentAction::NavigateRight},
    }};
    for (const auto& [chord, action] : table) {
        EXPECT_EQ(defaults.find(chord), std::optional<IntentAction>{action})
            << "key " << static_cast<int>(chord.key);
    }
    EXPECT_EQ(defaults.find(KeyChord{.key = Key::A}), std::nullopt);
    EXPECT_EQ(defaults.find(KeyChord{.key = Key::Enter, .modifiers = kShift}), std::nullopt);

    using coil::core::EditAction;
    constexpr KeyModifiers kControl{.control = true};
    constexpr KeyModifiers kControlShift{.shift = true, .control = true};
    const std::array<std::pair<KeyChord, EditAction>, 25> editing{{
        {KeyChord{.key = Key::Left, .modifiers = kControl}, EditAction::MoveWordLeft},
        {KeyChord{.key = Key::Right, .modifiers = kControl}, EditAction::MoveWordRight},
        {KeyChord{.key = Key::Left, .modifiers = kControlShift}, EditAction::SelectWordLeft},
        {KeyChord{.key = Key::Right, .modifiers = kControlShift}, EditAction::SelectWordRight},
        {KeyChord{.key = Key::Left, .modifiers = kShift}, EditAction::SelectLeft},
        {KeyChord{.key = Key::Right, .modifiers = kShift}, EditAction::SelectRight},
        {KeyChord{.key = Key::Home}, EditAction::MoveLineStart},
        {KeyChord{.key = Key::End}, EditAction::MoveLineEnd},
        {KeyChord{.key = Key::Home, .modifiers = kShift}, EditAction::SelectLineStart},
        {KeyChord{.key = Key::End, .modifiers = kShift}, EditAction::SelectLineEnd},
        {KeyChord{.key = Key::PageUp}, EditAction::MovePageUp},
        {KeyChord{.key = Key::PageDown}, EditAction::MovePageDown},
        {KeyChord{.key = Key::Up, .modifiers = kShift}, EditAction::SelectUp},
        {KeyChord{.key = Key::Down, .modifiers = kShift}, EditAction::SelectDown},
        {KeyChord{.key = Key::Backspace}, EditAction::DeleteLeft},
        {KeyChord{.key = Key::Delete}, EditAction::DeleteRight},
        {KeyChord{.key = Key::Backspace, .modifiers = kControl}, EditAction::DeleteWordLeft},
        {KeyChord{.key = Key::Delete, .modifiers = kControl}, EditAction::DeleteWordRight},
        {KeyChord{.key = Key::A, .modifiers = kControl}, EditAction::SelectAll},
        {KeyChord{.key = Key::X, .modifiers = kControl}, EditAction::Cut},
        {KeyChord{.key = Key::C, .modifiers = kControl}, EditAction::Copy},
        {KeyChord{.key = Key::V, .modifiers = kControl}, EditAction::Paste},
        {KeyChord{.key = Key::Z, .modifiers = kControl}, EditAction::Undo},
        {KeyChord{.key = Key::Z, .modifiers = kControlShift}, EditAction::Redo},
        {KeyChord{.key = Key::Y, .modifiers = kControl}, EditAction::Redo},
    }};
    using coil::platform::GamepadButton;
    const std::array<std::pair<GamepadButton, IntentAction>, 8> gamepad{{
        {GamepadButton::DPadUp, IntentAction::NavigateUp},
        {GamepadButton::DPadDown, IntentAction::NavigateDown},
        {GamepadButton::DPadLeft, IntentAction::NavigateLeft},
        {GamepadButton::DPadRight, IntentAction::NavigateRight},
        {GamepadButton::South, IntentAction::Activate},
        {GamepadButton::East, IntentAction::Cancel},
        {GamepadButton::RightShoulder, IntentAction::NavigateNext},
        {GamepadButton::LeftShoulder, IntentAction::NavigatePrevious},
    }};
    for (const auto& [button, action] : gamepad) {
        EXPECT_EQ(defaults.find(button), std::optional<IntentAction>{action})
            << "button " << static_cast<int>(button);
    }
    EXPECT_EQ(defaults.find(GamepadButton::North), std::nullopt);
    Bindings rebuilt;
    for (const auto& [chord, action] : table) {
        rebuilt.bind(chord, action);
    }
    for (const auto& [button, action] : gamepad) {
        rebuilt.bind(button, action);
    }
    for (const auto& [chord, action] : editing) {
        rebuilt.bind(chord, action);
    }
    EXPECT_EQ(Bindings::defaults(coil::platform::ShortcutStyle::Words), rebuilt)
        << "the defaults hold more than the tables";
    EXPECT_EQ(Bindings::defaults(), Bindings::defaults());
}

} // namespace
