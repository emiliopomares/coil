#pragma once

#include <coil/core/widget_handle.hpp>

#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

namespace coil::platform {
class FrameScheduler;
} // namespace coil::platform

namespace coil::core {

class Widget;

/// The key to UiContext's registration functions (passkey idiom). Only Widget can create one, so
/// widgets register only through Widget's constructor and destructor (SPEC-0035).
class WidgetRegistration {
    friend class Widget;
    WidgetRegistration() = default;
};

/// Owns the registry of live widgets (ADR-0005, SPEC-0035) and is bound to the thread that creates
/// it, its UI thread (ADR-0010). Neither copyable nor movable. Must outlive every widget registered
/// in it.
class UiContext {
public:
    UiContext();
    /// Precondition: no widget is registered.
    ~UiContext();
    UiContext(const UiContext&) = delete;
    UiContext& operator=(const UiContext&) = delete;
    UiContext(UiContext&&) = delete;
    UiContext& operator=(UiContext&&) = delete;

    /// The live widget `handle` refers to, or nullptr if the handle is null or stale. The pointer
    /// is valid only until the widget is destroyed: don't store it (ADR-0005). Precondition: called
    /// on the UI thread.
    [[nodiscard]] Widget* resolve(WidgetHandle handle) const;

    /// The number of live widgets registered in this context. Precondition: on the UI thread.
    [[nodiscard]] std::size_t widgetCount() const;

    /// Sets the frame scheduler that windows and widgets of this context request frames from
    /// (SPEC-0048), or none (nullptr). It must outlive its use. Precondition: on the UI thread.
    void setFrameScheduler(platform::FrameScheduler* scheduler);
    /// The frame scheduler set by setFrameScheduler, or nullptr.
    [[nodiscard]] platform::FrameScheduler* frameScheduler() const noexcept;

    /// True when called on this context's UI thread, the thread that created it (ADR-0010).
    [[nodiscard]] bool isUiThread() const;

    /// The widgets that ask for a popup window (Widget::requestPopupWindow), in the order they
    /// asked; some may be gone. Precondition: on the UI thread.
    [[nodiscard]] const std::vector<WidgetHandle>& popupRequests() const;
    /// For Widget only: `handle` asks for a popup window, or no longer does.
    void setPopupRequested(WidgetHandle handle, bool requested, WidgetRegistration key);

    /// Whether widgets may ask for popup windows: once a UiWindow that can make them exists, until
    /// one finds that it cannot. Otherwise widgets keep what they show inside their window.
    [[nodiscard]] bool popupWindowsAvailable() const noexcept {
        return m_popupWindowsPossible && !m_noPopupWindows;
    }

    /// For UiWindow: it can make popup windows; or it found that it cannot, from now on.
    void setPopupWindowsPossible() noexcept { m_popupWindowsPossible = true; }

    void setPopupWindowsUnavailable() noexcept { m_noPopupWindows = true; }

    /// Registers `widget` and returns its new handle. Called by Widget's constructor only.
    /// Precondition: on the UI thread.
    [[nodiscard]] WidgetHandle add(Widget& widget, WidgetRegistration key);

    /// Unregisters the live widget `handle` refers to. Called by Widget's destructor only.
    /// Precondition: on the UI thread; `handle` refers to a live widget.
    void remove(WidgetHandle handle, WidgetRegistration key);

private:
    struct Slot {
        Widget* widget = nullptr;
        /// The generation of the slot's current or next widget; starts at 1 (0 means null).
        std::uint32_t generation = 1;
    };

    void expectUiThread() const;

    std::vector<WidgetHandle> m_popupRequests;
    bool m_popupWindowsPossible = false;
    bool m_noPopupWindows = false;

    std::vector<Slot> m_slots;
    /// Indices of free slots, reused last-in first-out. Retired slots are never listed.
    std::vector<std::uint32_t> m_freeSlots;
    std::size_t m_liveCount = 0;
    std::thread::id m_uiThread;
    platform::FrameScheduler* m_frameScheduler = nullptr;
};

} // namespace coil::core
