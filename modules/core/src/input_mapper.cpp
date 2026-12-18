#include <coil/core/input_mapper.hpp>
#include <coil/core/intent.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>

#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace coil::core {

namespace {

using platform::Key;

/// Whether holding the key repeats the action (SPEC-0028 rule 4).
bool repeats(IntentAction action) {
    return action != IntentAction::Activate && action != IntentAction::Cancel;
}

/// The editing keys of `style`'s platforms.
void bindEditing(Bindings& bindings, platform::ShortcutStyle style) {
    const bool mac = style == platform::ShortcutStyle::Symbols;
    const platform::KeyModifiers command{.control = !mac, .super = mac};
    const platform::KeyModifiers word{.control = !mac, .alt = mac};
    const auto shifted = [](platform::KeyModifiers modifiers) {
        modifiers.shift = true;
        return modifiers;
    };
    const auto bind = [&bindings](Key key, platform::KeyModifiers modifiers, EditAction action) {
        bindings.bind(KeyChord{.key = key, .modifiers = modifiers}, action);
    };
    bind(Key::Left, word, EditAction::MoveWordLeft);
    bind(Key::Right, word, EditAction::MoveWordRight);
    bind(Key::Left, shifted(word), EditAction::SelectWordLeft);
    bind(Key::Right, shifted(word), EditAction::SelectWordRight);
    bind(Key::Left, shifted({}), EditAction::SelectLeft);
    bind(Key::Right, shifted({}), EditAction::SelectRight);
    bind(Key::Home, {}, EditAction::MoveLineStart);
    bind(Key::End, {}, EditAction::MoveLineEnd);
    bind(Key::Home, shifted({}), EditAction::SelectLineStart);
    bind(Key::End, shifted({}), EditAction::SelectLineEnd);
    bind(Key::PageUp, {}, EditAction::MovePageUp);
    bind(Key::PageDown, {}, EditAction::MovePageDown);
    bind(Key::Up, shifted({}), EditAction::SelectUp);
    bind(Key::Down, shifted({}), EditAction::SelectDown);
    bind(Key::Backspace, {}, EditAction::DeleteLeft);
    bind(Key::Delete, {}, EditAction::DeleteRight);
    bind(Key::Backspace, word, EditAction::DeleteWordLeft);
    bind(Key::Delete, word, EditAction::DeleteWordRight);
    bind(Key::A, command, EditAction::SelectAll);
    bind(Key::X, command, EditAction::Cut);
    bind(Key::C, command, EditAction::Copy);
    bind(Key::V, command, EditAction::Paste);
    bind(Key::Z, command, EditAction::Undo);
    bind(Key::Z, shifted(command), EditAction::Redo);
    if (mac) {
        bind(Key::Left, command, EditAction::MoveLineStart);
        bind(Key::Right, command, EditAction::MoveLineEnd);
        bind(Key::Left, shifted(command), EditAction::SelectLineStart);
        bind(Key::Right, shifted(command), EditAction::SelectLineEnd);
    } else {
        bind(Key::Y, command, EditAction::Redo);
    }
}

Intent toIntent(IntentAction action, platform::WindowId window) {
    const auto navigate = [window](NavigationDirection direction) {
        return Intent{Navigate{.window = window, .direction = direction}};
    };
    switch (action) {
    case IntentAction::Activate:
        return Activate{.window = window};
    case IntentAction::Cancel:
        return Cancel{.window = window};
    case IntentAction::NavigateUp:
        return navigate(NavigationDirection::Up);
    case IntentAction::NavigateDown:
        return navigate(NavigationDirection::Down);
    case IntentAction::NavigateLeft:
        return navigate(NavigationDirection::Left);
    case IntentAction::NavigateRight:
        return navigate(NavigationDirection::Right);
    case IntentAction::NavigateNext:
        return navigate(NavigationDirection::Next);
    case IntentAction::NavigatePrevious:
        return navigate(NavigationDirection::Previous);
    }
    return Cancel{.window = window}; // Not reached: every action is handled above.
}

} // namespace

Bindings Bindings::defaults(platform::ShortcutStyle style) {
    Bindings bindings;
    bindings.bind(KeyChord{.key = Key::Enter}, IntentAction::Activate);
    bindings.bind(KeyChord{.key = Key::Space}, IntentAction::Activate);
    bindings.bind(KeyChord{.key = Key::Escape}, IntentAction::Cancel);
    bindings.bind(KeyChord{.key = Key::Tab}, IntentAction::NavigateNext);
    bindings.bind(KeyChord{.key = Key::Tab, .modifiers = {.shift = true}},
                  IntentAction::NavigatePrevious);
    bindings.bind(KeyChord{.key = Key::Up}, IntentAction::NavigateUp);
    bindings.bind(KeyChord{.key = Key::Down}, IntentAction::NavigateDown);
    bindings.bind(KeyChord{.key = Key::Left}, IntentAction::NavigateLeft);
    bindings.bind(KeyChord{.key = Key::Right}, IntentAction::NavigateRight);
    bindEditing(bindings, style);
    using platform::GamepadButton;
    bindings.bind(GamepadButton::DPadUp, IntentAction::NavigateUp);
    bindings.bind(GamepadButton::DPadDown, IntentAction::NavigateDown);
    bindings.bind(GamepadButton::DPadLeft, IntentAction::NavigateLeft);
    bindings.bind(GamepadButton::DPadRight, IntentAction::NavigateRight);
    bindings.bind(GamepadButton::South, IntentAction::Activate);
    bindings.bind(GamepadButton::East, IntentAction::Cancel);
    bindings.bind(GamepadButton::RightShoulder, IntentAction::NavigateNext);
    bindings.bind(GamepadButton::LeftShoulder, IntentAction::NavigatePrevious);
    return bindings;
}

void Bindings::bind(platform::GamepadButton button, IntentAction action) {
    m_gamepad.insert_or_assign(button, action);
}

void Bindings::unbind(platform::GamepadButton button) {
    m_gamepad.erase(button);
}

std::optional<IntentAction> Bindings::find(platform::GamepadButton button) const {
    const auto found = m_gamepad.find(button);
    return found != m_gamepad.end() ? std::optional{found->second} : std::nullopt;
}

void Bindings::bind(KeyChord chord, IntentAction action) {
    m_edits.erase(chord);
    m_actions.insert_or_assign(chord, action);
}

void Bindings::bind(KeyChord chord, EditAction action) {
    m_actions.erase(chord);
    m_edits.insert_or_assign(chord, action);
}

void Bindings::unbind(KeyChord chord) {
    m_edits.erase(chord);
    m_actions.erase(chord);
}

std::optional<IntentAction> Bindings::find(KeyChord chord) const {
    const auto found = m_actions.find(chord);
    if (found == m_actions.end()) {
        return std::nullopt;
    }
    return found->second;
}

std::optional<EditAction> Bindings::findEdit(KeyChord chord) const {
    const auto found = m_edits.find(chord);
    return found != m_edits.end() ? std::optional{found->second} : std::nullopt;
}

InputMapper::InputMapper(Bindings bindings)
    : m_bindings(std::move(bindings)) {}

const Bindings& InputMapper::bindings() const noexcept {
    return m_bindings;
}

void InputMapper::setBindings(Bindings bindings) {
    m_bindings = std::move(bindings);
}

std::vector<Intent> InputMapper::map(const platform::RawInputEvent& event) const {
    std::vector<Intent> intents;
    if (const auto* pad = std::get_if<platform::GamepadPressed>(&event)) {
        if (const auto action = m_bindings.find(pad->button)) {
            intents.push_back(toIntent(*action, pad->window));
        }
        return intents;
    }
    if (const auto* key = std::get_if<platform::KeyPressed>(&event)) {
        // Exact chords only; releases give nothing (rule 3).
        const KeyChord chord{.key = key->key, .modifiers = key->modifiers};
        const auto action = m_bindings.find(chord);
        if (action && (!key->repeat || repeats(*action))) {
            intents.push_back(toIntent(*action, key->window));
            if (auto* activate = std::get_if<Activate>(&intents.back())) {
                activate->typed = chord == KeyChord{.key = Key::Space};
            }
        } else if (const auto edit = m_bindings.findEdit(chord)) {
            intents.emplace_back(Edit{.window = key->window, .action = *edit});
        }
    } else if (const auto* moved = std::get_if<platform::PointerMoved>(&event)) {
        intents.emplace_back(PointerMove{.window = moved->window,
                                         .pointer = moved->pointer,
                                         .position = moved->position,
                                         .kind = moved->kind,
                                         .pressure = moved->pressure});
    } else if (const auto* pressed = std::get_if<platform::PointerPressed>(&event)) {
        intents.emplace_back(PointerDown{.window = pressed->window,
                                         .pointer = pressed->pointer,
                                         .button = pressed->button,
                                         .position = pressed->position,
                                         .modifiers = pressed->modifiers,
                                         .clicks = pressed->clicks,
                                         .kind = pressed->kind,
                                         .pressure = pressed->pressure});
    } else if (const auto* released = std::get_if<platform::PointerReleased>(&event)) {
        intents.emplace_back(PointerUp{.window = released->window,
                                       .pointer = released->pointer,
                                       .button = released->button,
                                       .position = released->position,
                                       .kind = released->kind});
        if (released->button == platform::PointerButton::Secondary) {
            // A secondary release also asks for a context menu, after the release itself.
            intents.emplace_back(
                OpenContextMenu{.window = released->window, .position = released->position});
        }
    } else if (const auto* scrolled = std::get_if<platform::PointerScrolled>(&event)) {
        intents.emplace_back(Scroll{.window = scrolled->window,
                                    .position = scrolled->position,
                                    .deltaX = scrolled->deltaX,
                                    .deltaY = scrolled->deltaY});
    } else if (const auto* text = std::get_if<platform::TextEntered>(&event)) {
        intents.emplace_back(TextInput{.window = text->window, .text = text->text});
    } else if (const auto* composing = std::get_if<platform::TextComposing>(&event)) {
        intents.emplace_back(ComposeText{.window = composing->window,
                                         .text = composing->text,
                                         .cursor = composing->cursor,
                                         .selected = composing->selected});
    } else if (const auto* dropped = std::get_if<platform::FilesDropped>(&event);
               dropped != nullptr && !dropped->paths.empty()) {
        intents.emplace_back(DropFiles{
            .window = dropped->window, .position = dropped->position, .paths = dropped->paths});
    }
    return intents;
}

} // namespace coil::core
