#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace coil::widgets {

enum class NotificationKind : std::uint8_t { Info, Success, Warning, Error };

struct Notification {
    NotificationKind kind = NotificationKind::Info;
    std::string text;
    /// Stays until it is closed, in place of going by itself.
    bool stays = false;
    /// The name of something to do about it; empty for nothing.
    std::string action;
    /// Runs inside event handling, after the notification is gone.
    std::function<void()> onAction;
};

struct NotificationStyle {
    TextStyle text;
    /// Of the action's name.
    render::Color action = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    render::Color background = render::Color::fromRgba8(0x32, 0x32, 0x3C);
    render::Color border = render::Color::fromRgba8(0x55, 0x55, 0x64);
    render::Color close = render::Color::fromRgba8(0x9A, 0x9A, 0xA6);
    /// Of the strip that tells the kind.
    render::Color info = render::Color::fromRgba8(0x3B, 0x82, 0xF6);
    render::Color success = render::Color::fromRgba8(0x66, 0xBB, 0x6A);
    render::Color warning = render::Color::fromRgba8(0xF2, 0xC2, 0x30);
    render::Color error = render::Color::fromRgba8(0xE5, 0x53, 0x4B);
    float width = 300.0F;
    float padding = 10.0F;
    float cornerRadius = 6.0F;
    /// Between two of them, and between them and the corner of the window.
    float spacing = 8.0F;
    /// How long one stays that goes by itself.
    platform::Clock::Duration duration = std::chrono::seconds{5};
    /// With more than these, the oldest goes.
    std::size_t most = 5;
    /// Under it; none by default.
    render::Shadow shadow;
    /// How long one takes to appear, and to go when its time is over.
    platform::Clock::Duration fade{};
};

/// Short messages in the bottom right corner, the newest at the bottom, which go by themselves
/// after a while or are closed. None goes while the pointer is over one of them. Make it a child of
/// a stacking root that covers the window, above what it may cover. It lets the pointer through
/// where there is no message. notify() does not change the tree, so it may be called any time on
/// the UI thread. Automation: role List, name = the texts, a line each. Borrows the shaper and the
/// clock, which must outlive it.
class NotificationLayer final : public core::Widget {
public:
    /// Precondition: `style.most` is above 0.
    NotificationLayer(core::UiContext& context, const render::TextShaper& shaper,
                      const platform::Clock& clock, NotificationStyle style);

    /// Shows `notification`. Fails as Label::create does.
    [[nodiscard]] foundation::Expected<void> notify(Notification notification);

    /// How many there are; the oldest is the first.
    [[nodiscard]] std::size_t count() const noexcept { return m_shown.size(); }

    /// Precondition, here and below: `index` < count().
    [[nodiscard]] const std::string& text(std::size_t index) const;
    /// Closes one.
    void dismiss(std::size_t index);

    /// From the last layout.
    [[nodiscard]] foundation::Rect boxBounds(std::size_t index) const;
    /// Where to press to close one.
    [[nodiscard]] foundation::Rect closeBounds(std::size_t index) const;
    /// Where to press for its action, or nullopt without one.
    [[nodiscard]] std::optional<foundation::Rect> actionBounds(std::size_t index) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// Takes no room of its own.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Lets go those whose time is over, once per frame.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] bool hitTest(foundation::Point position) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    struct Shown {
        Notification what;
        render::TextLayout lines;
        render::MeasuredText action;
        platform::Clock::TimePoint since;
        platform::Clock::TimePoint until;
        foundation::Rect box;
    };

    [[nodiscard]] std::optional<std::size_t> indexAt(foundation::Point position) const;
    [[nodiscard]] float heightOf(const Shown& shown) const;
    [[nodiscard]] render::Color colorOf(NotificationKind kind) const;
    /// Less than 1 while it appears or goes.
    [[nodiscard]] float opacityOf(const Shown& shown) const;
    void setHovered(bool hovered);
    /// Asks for a frame when the next one's time is over.
    void waitForNext() const;
    void press(foundation::Point position);

    const render::TextShaper* m_shaper;
    const platform::Clock* m_clock;
    NotificationStyle m_style;
    std::vector<Shown> m_shown;
    bool m_hovered = false;
};

} // namespace coil::widgets
