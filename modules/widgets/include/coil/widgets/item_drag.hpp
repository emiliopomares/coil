#pragma once

#include <coil/core/drag.hpp>
#include <coil/widgets/item_selection.hpp>

#include <cstdint>
#include <functional>
#include <optional>

namespace coil::widgets {

/// Where something is dropped, seen from an item.
enum class DropPlace : std::uint8_t { Before, On, After };

/// Something dropped on a list or a tree.
struct ItemDrop {
    core::DragPayload payload;
    /// Nothing: beside all the items, with place On.
    std::optional<ItemId> item;
    DropPlace place = DropPlace::On;
};

/// What can be dragged from and to a list or a tree. The callbacks run inside event handling: they
/// must not destroy the view. Each may be empty, for a view that does not do that.
struct ItemDragging {
    /// What the selected items, one of which is under the pointer, are dragged as.
    std::function<std::optional<core::DragPayload>()> start;
    /// Whether the view takes this drop.
    std::function<bool(const ItemDrop&)> accepts;
    /// Does what the drop stands for; accepts() was true for it.
    std::function<void(const ItemDrop&)> onDrop;
};

/// Where a drop on `item` goes with the pointer at `fraction` (0 to 1) of the item's length: near
/// an end between the items and else on it, or the other way round if only that is accepted.
/// nullopt if nothing is.
[[nodiscard]] std::optional<DropPlace> dropPlaceFor(const ItemDragging& dragging,
                                                    const core::DragPayload& payload, ItemId item,
                                                    float fraction);

} // namespace coil::widgets
