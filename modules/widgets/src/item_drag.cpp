#include <coil/core/drag.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/item_selection.hpp>

#include <array>
#include <optional>

namespace coil::widgets {

std::optional<DropPlace> dropPlaceFor(const ItemDragging& dragging,
                                      const core::DragPayload& payload, ItemId item,
                                      float fraction) {
    if (!dragging.accepts) {
        return std::nullopt;
    }
    constexpr float kEnd = 0.25F; // The part at each end that means "between".
    const DropPlace side = fraction < 0.5F ? DropPlace::Before : DropPlace::After;
    const bool nearEnd = fraction < kEnd || fraction > 1.0F - kEnd;
    const std::array places =
        nearEnd ? std::array{side, DropPlace::On} : std::array{DropPlace::On, side};
    for (const DropPlace place : places) {
        if (dragging.accepts({.payload = payload, .item = item, .place = place})) {
            return place;
        }
    }
    return std::nullopt;
}

} // namespace coil::widgets
