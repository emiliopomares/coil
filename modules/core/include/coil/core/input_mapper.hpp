#pragma once

#include <coil/core/intent.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>

#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

namespace coil::core {

/// A key with an exact set of modifiers, e.g. Shift+Tab.
struct KeyChord {
    platform::Key key = platform::Key::A;
    platform::KeyModifiers modifiers{};

    friend constexpr bool operator==(const KeyChord&, const KeyChord&) = default;

    friend constexpr auto operator<=>(const KeyChord& a, const KeyChord& b) {
        const auto tie = [](const KeyChord& chord) {
            return std::tuple{chord.key, chord.modifiers.shift, chord.modifiers.control,
                              chord.modifiers.alt, chord.modifiers.super};
        };
        return tie(a) <=> tie(b);
    }
};

/// What a key binding produces.
enum class IntentAction : std::uint8_t {
    Activate,
    Cancel,
    NavigateUp,
    NavigateDown,
    NavigateLeft,
    NavigateRight,
    NavigateNext,
    NavigatePrevious,
};

/// Key bindings: each chord maps to at most one action (SPEC-0028). A value type.
class Bindings {
public:
    /// The default bindings (SPEC-0028 rule 2): Enter and Space activate, Escape cancels, Tab and
    /// Shift+Tab move through the focus order, arrows navigate. On a gamepad the D-pad navigates,
    /// South activates, East cancels, and the right and left shoulders go to the next and previous
    /// widget in the focus order. The editing keys are those of
    /// `style`'s platforms: e.g. Alt+Left goes back a word and Command+C copies on macOS,
    /// Control+Left and Control+C elsewhere.
    [[nodiscard]] static Bindings
    defaults(platform::ShortcutStyle style = platform::shortcutStyle());

    /// Binds `chord` to `action`, replacing any action it had.
    void bind(KeyChord chord, IntentAction action);
    void bind(KeyChord chord, EditAction action);
    /// Binds a gamepad button to `action`, replacing any action it had.
    void bind(platform::GamepadButton button, IntentAction action);
    /// Removes the chord's binding, if any.
    void unbind(KeyChord chord);
    void unbind(platform::GamepadButton button);
    /// The gamepad button's action, if it is bound.
    [[nodiscard]] std::optional<IntentAction> find(platform::GamepadButton button) const;
    /// The chord's action, if it is bound to an IntentAction.
    [[nodiscard]] std::optional<IntentAction> find(KeyChord chord) const;
    /// The chord's action, if it is bound to an EditAction.
    [[nodiscard]] std::optional<EditAction> findEdit(KeyChord chord) const;

    friend bool operator==(const Bindings&, const Bindings&) = default;

private:
    std::map<KeyChord, IntentAction> m_actions;
    std::map<KeyChord, EditAction> m_edits; ///< No chord is in both.
    std::map<platform::GamepadButton, IntentAction> m_gamepad;
};

/// Turns raw input into intents (ADR-0007 layer 2). Stateless apart from its bindings.
class InputMapper {
public:
    explicit InputMapper(Bindings bindings = Bindings::defaults());

    [[nodiscard]] const Bindings& bindings() const noexcept;
    /// Replaces all bindings; affects later map() calls only.
    void setBindings(Bindings bindings);

    /// The intents for one raw event: none or one (SPEC-0028 rules 3-7), except that a secondary
    /// button release gives its PointerUp followed by an OpenContextMenu at the same position.
    /// FilesDropped gives DropFiles, or nothing when it lists no paths. A gamepad press gives its
    /// button's action; a release gives nothing.
    [[nodiscard]] std::vector<Intent> map(const platform::RawInputEvent& event) const;

private:
    Bindings m_bindings;
};

} // namespace coil::core
