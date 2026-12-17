#pragma once

#include <cstdint>

namespace coil::core {

class UiContext;

/// Refers to a widget without owning it (ADR-0005, SPEC-0035). Resolve it with UiContext::resolve,
/// which gives nullptr once the widget is gone. Meaningful only for the UiContext that issued it.
class WidgetHandle {
public:
    /// The null handle: refers to no widget.
    constexpr WidgetHandle() noexcept = default;

    /// True for the null handle (a default-constructed one). A non-null handle may still be stale.
    [[nodiscard]] constexpr bool isNull() const noexcept { return m_generation == 0; }

    /// A number that no other handle of the same UiContext has: for maps, and ids of items that
    /// stand for widgets.
    [[nodiscard]] constexpr std::uint64_t key() const noexcept {
        return (std::uint64_t{m_generation} << 32U) | m_slot;
    }

    friend constexpr bool operator==(WidgetHandle, WidgetHandle) noexcept = default;

private:
    friend class UiContext;

    constexpr WidgetHandle(std::uint32_t slot, std::uint32_t generation) noexcept
        : m_slot{slot}
        , m_generation{generation} {}

    std::uint32_t m_slot = 0;
    /// 0 means null; live widgets have generations from 1.
    std::uint32_t m_generation = 0;
};

} // namespace coil::core
