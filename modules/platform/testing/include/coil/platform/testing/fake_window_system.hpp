#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/window_system.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace coil::platform::testing {

/// In-memory WindowSystem for tests. No OS resources; deterministic ids starting at 1. Also the
/// InputSource for its windows (SPEC-0026 Q1).
class FakeWindowSystem final : public WindowSystem, public InputSource {
public:
    /// Uses its own FakeClock, starting at the time point zero.
    FakeWindowSystem();
    /// Waits advance `clock`, which must outlive this object.
    explicit FakeWindowSystem(FakeClock& clock);
    ~FakeWindowSystem() override = default;

    FakeWindowSystem(const FakeWindowSystem&) = delete;
    FakeWindowSystem& operator=(const FakeWindowSystem&) = delete;
    FakeWindowSystem(FakeWindowSystem&&) = delete;
    FakeWindowSystem& operator=(FakeWindowSystem&&) = delete;

    [[nodiscard]] Expected<WindowId> createWindow(const WindowDesc& desc) override;
    [[nodiscard]] Expected<void> destroyWindow(WindowId id) override;
    [[nodiscard]] std::vector<WindowId> windows() const override;
    [[nodiscard]] Expected<std::string> title(WindowId id) const override;
    [[nodiscard]] Expected<void> setTitle(WindowId id, std::string_view title) override;
    [[nodiscard]] Expected<WindowSize> size(WindowId id) const override;
    [[nodiscard]] Expected<void> setSize(WindowId id, WindowSize size) override;
    [[nodiscard]] Expected<bool> resizable(WindowId id) const override;
    [[nodiscard]] Expected<WindowSizeLimits> sizeLimits(WindowId id) const override;
    [[nodiscard]] Expected<void> setSizeLimits(WindowId id, WindowSizeLimits limits) override;
    [[nodiscard]] Expected<WindowSize> pixelSize(WindowId id) const override;
    [[nodiscard]] Expected<float> displayScale(WindowId id) const override;
    [[nodiscard]] Expected<void> presentImage(WindowId id, const Image& image) override;
    [[nodiscard]] Expected<void> setCursor(WindowId id, CursorShape shape) override;
    [[nodiscard]] Expected<ScreenPoint> position(WindowId id) const override;
    [[nodiscard]] Expected<void> setPosition(WindowId id, ScreenPoint point) override;
    [[nodiscard]] Expected<void> setTextInputArea(WindowId id, Rect area) override;
    [[nodiscard]] Expected<void> cancelComposition(WindowId id) override;
    [[nodiscard]] std::vector<WindowEvent> pollEvents() override;
    [[nodiscard]] std::vector<WindowEvent> waitEvents(Clock::Duration timeout) override;

    void wake() noexcept override { m_woken = true; }

    [[nodiscard]] std::vector<RawInputEvent> pollInput() override;

    /// Test control: queues `event` for pollInput(), as if a device produced it. Fails with
    /// NotFound (queuing nothing) if the event's window is not live.
    [[nodiscard]] Expected<void> injectInput(RawInputEvent event);

    /// Test control: queues CloseRequested for `id`, as if the OS had sent it.
    /// Fails with NotFound if `id` is not a live window.
    [[nodiscard]] Expected<void> requestClose(WindowId id);

    /// Test control: resizes `id` as if the user dragged its edge. Same rules and errors as
    /// setSize.
    [[nodiscard]] Expected<void> userResize(WindowId id, WindowSize size);

    /// Test control: moves `id` as if the user dragged its title bar. Fails with NotFound for an
    /// unknown window.
    [[nodiscard]] Expected<void> userMove(WindowId id, ScreenPoint point);

    /// Where a window created without a position goes: the first at kDefaultPosition, each next one
    /// kCascade further right and down (SPEC-0052 AC2).
    static constexpr ScreenPoint kDefaultPosition{.x = 100, .y = 100};
    static constexpr std::int32_t kCascade = 30;

    /// Test control: changes `id`'s display scale as if it moved to another display. Fails with
    /// NotFound for an unknown window and InvalidArgument unless `scale` is finite and > 0.
    [[nodiscard]] Expected<void> changeDisplayScale(WindowId id, float scale);

    /// Test control: what the window shows, at its pixel size. Opaque black before any present and
    /// after each pixel-size change. Fails with NotFound for an unknown window.
    [[nodiscard]] Expected<Image> framebuffer(WindowId id) const;

    /// Test control: the cursor shape last set for the window (Arrow until one is set), and how
    /// many times setCursor succeeded for it. Fail with NotFound for an unknown window.
    [[nodiscard]] Expected<CursorShape> cursor(WindowId id) const;
    [[nodiscard]] Expected<int> cursorChanges(WindowId id) const;

    /// Test control: the text input area last set for the window (nullopt until one is set), and
    /// how many times cancelComposition was called for it. Fail with NotFound for an unknown
    /// window.
    [[nodiscard]] Expected<std::optional<Rect>> textInputArea(WindowId id) const;
    [[nodiscard]] Expected<int> cancelledCompositions(WindowId id) const;

    /// Test control: whether createWindow makes popup windows (default) or fails with Unavailable
    /// for them, as a window system without popups does.
    void setPopups(bool supported) { m_popups = supported; }

    /// Test control: what makes `id` a popup (nullopt for a window of its own), with its offset as
    /// it is now. Fails with NotFound for an unknown window.
    [[nodiscard]] Expected<std::optional<PopupPlacement>> popup(WindowId id) const;

    /// Test control: runs each time waitEvents would block (no pending events or input, timeout >
    /// 0), before time advances. If it queues events or injects input, waitEvents returns (the
    /// events, if any) without advancing time (SPEC-0046 fake rule F1).
    void setWaitHook(std::function<void()> hook);

    /// The clock that waits advance.
    [[nodiscard]] const FakeClock& clock() const;

private:
    struct Window {
        WindowId id;
        std::string title;
        WindowSize size;
        bool resizable = false;
        WindowSizeLimits limits;
        float scale = 1.0F; ///< Display scale; pixels per DIP.
        Image frame;        ///< What the window shows, at its pixel size (SPEC-0022).
        CursorShape cursor = CursorShape::Arrow; ///< As last set (SPEC-0051).
        int cursorChanges = 0;                   ///< Successful setCursor calls.
        ScreenPoint position;                    ///< Content top-left on the desktop.
        std::optional<Rect> textInputArea;       ///< As last set.
        std::optional<PopupPlacement> popup;     ///< Its offset follows setPosition.
        int cancelledCompositions = 0;           ///< cancelComposition calls.
    };

    /// The live window with `id`, or nullptr.
    [[nodiscard]] auto* find(this auto& self, WindowId id);

    /// Sets the window's size (already valid and within its limits) and queues Resized if it
    /// changed, replacing any pending Resized for that window (SPEC-0010 rules 2, 4, 9).
    void resize(Window& window, WindowSize size);

    std::vector<Window> m_windows;      ///< Live windows, in creation order.
    std::vector<WindowEvent> m_events;  ///< Events not yet returned by pollEvents().
    std::vector<RawInputEvent> m_input; ///< Input not yet returned by pollInput().
    std::uint64_t m_nextId = 1;         ///< Next id to issue; ids are never reused.
    std::int32_t m_cascaded = 0;        ///< Windows placed at a default position so far.
    FakeClock m_ownClock;               ///< Used when no external clock is given.
    FakeClock* m_clock;                 ///< The clock waits advance (never null).
    std::atomic<bool> m_woken = false;  ///< wake() was called since the last wait.
    std::function<void()> m_waitHook;   ///< Optional; see setWaitHook().
    bool m_popups = true;               ///< See setPopups().
};

} // namespace coil::platform::testing
