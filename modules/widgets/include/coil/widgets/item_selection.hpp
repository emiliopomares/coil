#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace coil::widgets {

/// Identifies an item of a list, whatever its place. Chosen by the app; unique within one list.
struct ItemId {
    std::uint64_t value = 0;

    friend constexpr auto operator<=>(ItemId, ItemId) = default;
};

/// How many items the user can select.
enum class SelectionMode : std::uint8_t { None, Single, Multiple };

/// Which items of a list are selected, and the two that the next step starts from: the current
/// item, which the keyboard moves, and the anchor, where a range starts. It knows nothing about the
/// order of the items. Each change returns whether the selected items changed.
class ItemSelection {
public:
    explicit ItemSelection(SelectionMode mode = SelectionMode::Single)
        : m_mode{mode} {}

    [[nodiscard]] SelectionMode mode() const noexcept { return m_mode; }

    [[nodiscard]] bool contains(ItemId id) const;

    /// The selected items, by id.
    [[nodiscard]] const std::vector<ItemId>& ids() const noexcept { return m_ids; }

    [[nodiscard]] std::optional<ItemId> current() const noexcept { return m_current; }

    [[nodiscard]] std::optional<ItemId> anchor() const noexcept { return m_anchor; }

    /// Selects `ids` and nothing else: at most one in Single mode (the first), none in None. The
    /// last becomes the current item and the anchor.
    [[nodiscard]] bool assign(std::vector<ItemId> ids);
    /// Adds or removes `id`, which becomes the current item and the anchor. Outside Multiple mode
    /// it only selects `id`.
    [[nodiscard]] bool toggle(ItemId id);
    /// Selects `range`, the items from the anchor to `current`, and keeps the anchor.
    /// Precondition: Multiple mode.
    [[nodiscard]] bool extend(std::vector<ItemId> range, ItemId current);
    [[nodiscard]] bool clear();
    /// Drops the items for which `exists` is false.
    [[nodiscard]] bool prune(const std::function<bool(ItemId)>& exists);

private:
    /// Replaces the selected items by `ids`, in any order and with repeats.
    [[nodiscard]] bool replace(std::vector<ItemId> ids);

    SelectionMode m_mode;
    std::vector<ItemId> m_ids; ///< Sorted, without repeats.
    std::optional<ItemId> m_current;
    std::optional<ItemId> m_anchor;
};

} // namespace coil::widgets
