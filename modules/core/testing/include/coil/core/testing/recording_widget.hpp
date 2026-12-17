#pragma once

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

/// Test support for widget code (ADR-0003 Amendment 1, SPEC-0045). Linked only by tests.
namespace coil::core::testing {

/// The number of Intent alternatives.
inline constexpr std::size_t kIntentCount = std::variant_size_v<Intent>;

/// The name of each Intent alternative, by index. Adding an alternative to Intent without naming
/// it here fails to compile.
inline constexpr std::array<std::string_view, 16> kIntentNames{
    "Activate",        "Cancel",    "Navigate",     "Scroll",       "PointerMove", "PointerDown",
    "PointerUp",       "TextInput", "PointerEnter", "PointerLeave", "FocusGained", "FocusLost",
    "OpenContextMenu", "DropFiles", "Edit",         "ComposeText"};
static_assert(kIntentNames.size() == kIntentCount, "name every Intent alternative in kIntentNames");

namespace detail {

/// The index of `T` among the alternatives of `Variant`.
template <typename T, typename Variant>
struct AlternativeIndex;

template <typename T, typename... Ts>
struct AlternativeIndex<T, std::variant<Ts...>> {
    static constexpr std::size_t kValue = [] {
        constexpr std::array<bool, sizeof...(Ts)> kMatches{std::is_same_v<T, Ts>...};
        return static_cast<std::size_t>(
            std::distance(kMatches.begin(), std::ranges::find(kMatches, true)));
    }();
    static_assert(kValue < sizeof...(Ts), "not an alternative of the variant");
};

} // namespace detail

/// The name of `intent`'s alternative ("PointerDown", …).
[[nodiscard]] std::string_view intentName(const Intent& intent);

/// One delivery to a RecordingWidget.
struct Delivery {
    std::string receiver;      ///< The receiving widget's name.
    std::string_view type;     ///< intentName() of the intent.
    std::uint64_t pointer = 0; ///< The intent's pointer id, or 0 if it carries none.
    WidgetHandle target;       ///< RoutedIntent::target().

    friend bool operator==(const Delivery&, const Delivery&) = default;

    /// "{receiver, type, P<pointer>}": readable GoogleTest failure output.
    friend std::ostream& operator<<(std::ostream& os, const Delivery& delivery);
};

using DeliveryLog = std::vector<Delivery>;

/// A widget that records every intent it receives into a log and answers with configured replies.
class RecordingWidget final : public Widget {
public:
    /// `log` must outlive the widget.
    RecordingWidget(UiContext& context, std::string name, DeliveryLog& log);

    [[nodiscard]] const std::string& name() const noexcept { return m_name; }

    /// The reply to intents with no per-type reply (initially unhandled).
    void setDefaultReply(Reply reply);

    /// The reply to intents of type `IntentType`, replacing any earlier one for that type.
    template <typename IntentType>
    void setReply(Reply reply) {
        setReplyAt(detail::AlternativeIndex<IntentType, Intent>::kValue, reply);
    }

    /// Runs `action` after logging an intent of type `IntentType` and before replying. The action
    /// may destroy this widget; nothing of it is touched afterwards.
    template <typename IntentType>
    void setAction(std::function<void()> action) {
        setActionAt(detail::AlternativeIndex<IntentType, Intent>::kValue, std::move(action));
    }

    /// Intents of these types are answered unhandled, without logging or actions.
    template <typename... IntentTypes>
    void ignore() {
        (ignoreAt(detail::AlternativeIndex<IntentTypes, Intent>::kValue), ...);
    }

    /// The cursor this widget wants wherever it is asked (SPEC-0051); nullopt (initially) leaves
    /// the choice to its parent.
    void setCursor(std::optional<platform::CursorShape> shape) { m_cursor = shape; }

    [[nodiscard]] Reply onIntent(const RoutedIntent& event) override;

    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point /*position*/) const override {
        return m_cursor;
    }

private:
    void setReplyAt(std::size_t index, Reply reply);
    void setActionAt(std::size_t index, std::function<void()> action);
    void ignoreAt(std::size_t index);

    std::string m_name;
    DeliveryLog* m_log;
    Reply m_default = Reply::unhandled();
    std::array<std::optional<Reply>, kIntentCount> m_replies{};
    std::array<std::function<void()>, kIntentCount> m_actions{};
    std::array<bool, kIntentCount> m_ignored{};
    std::optional<platform::CursorShape> m_cursor;
};

/// Adds a RecordingWidget child to `parent` with `chain`, and returns it. Precondition: `chain` is
/// accepted by setModifiers.
RecordingWidget& addRecordingChild(Widget& parent, std::string name, DeliveryLog& log,
                                   layout::ModifierChain chain = {});

/// A PointerMove of `pointer` to `position`, in the default window.
[[nodiscard]] Intent pointerMove(platform::PointerId pointer, Point position);

/// A Primary PointerDown of `pointer` at `position`, in the default window.
[[nodiscard]] Intent pointerDown(platform::PointerId pointer, Point position);

/// A Primary PointerUp of `pointer` at `position`, in the default window.
[[nodiscard]] Intent pointerUp(platform::PointerId pointer, Point position);

/// A Scroll of one step down (deltas 0, 1) at `position`, in the default window.
[[nodiscard]] Intent scrollAt(Point position);

} // namespace coil::core::testing
