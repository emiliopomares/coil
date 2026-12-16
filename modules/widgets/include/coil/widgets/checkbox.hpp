#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/pressable.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace coil::widgets {

/// How checkboxes and radio buttons look.
struct CheckStyle {
    TextStyle text;
    render::Color disabledText = render::Color::fromRgba8(0x6A, 0x6A, 0x7A);
    render::Color background = render::Color::fromRgba8(0x1B, 0x1B, 0x21);
    render::Color border = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    render::Color hoveredBorder = render::Color::fromRgba8(0x9A, 0x9A, 0xA6);
    render::Color focusRing = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    /// Behind the mark of one that is checked, and the mark.
    render::Color checked = render::Color::fromRgba8(0x3B, 0x82, 0xF6);
    render::Color mark = render::Color::fromRgba8(0xFF, 0xFF, 0xFF);
    float boxSize = 16.0F;
    float cornerRadius = 3.0F;
    /// Between the box and the text.
    float gap = 8.0F;
    /// The least height of a checkbox, and of each option of a group.
    float rowHeight = 24.0F;
};

enum class CheckState : std::uint8_t {
    Unchecked,
    Checked,
    Mixed ///< It stands for several values that differ.
};

/// A box to check, with a text beside it. A click (see Pressable) checks it, or unchecks it if it
/// was checked, and calls onChange. Automation: role CheckBox, name = its text, value = whether it
/// is checked, action "press". UI thread only.
class Checkbox : public Pressable {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// An unchecked box; `text` may be empty. Fails as Label::create does.
    [[nodiscard]] static Expected<std::unique_ptr<Checkbox>>
    create(core::UiContext& context, const render::TextShaper& shaper, CheckStyle style,
           std::string text);

    /// For create() only (passkey).
    Checkbox(ConstructionKey key, core::UiContext& context, CheckStyle style, std::string text,
             render::MeasuredText line);

    [[nodiscard]] CheckState state() const noexcept { return m_state; }

    [[nodiscard]] bool isChecked() const noexcept { return m_state == CheckState::Checked; }

    /// Does not call onChange.
    void setState(CheckState state);

    void setChecked(bool checked) {
        setState(checked ? CheckState::Checked : CheckState::Unchecked);
    }

    /// Called with whether it is checked after each click, on the UI thread.
    void setOnChange(std::function<void(bool)> onChange);

protected:
    void clicked() override;
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    CheckStyle m_style;
    std::string m_text;
    render::MeasuredText m_line;
    std::function<void(bool)> m_onChange;
    CheckState m_state = CheckState::Unchecked;
};

/// Options one above the other, of which one is selected: by a click on it, or with the arrow keys
/// while focused. The group takes focus as a whole. Automation: role List, value = the selected
/// option's text. UI thread only.
class RadioGroup : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

    struct Option {
        std::string text;
        render::MeasuredText line;
    };

public:
    /// A group with its first option selected. Fails with InvalidArgument if there are no options,
    /// and as Label::create does.
    [[nodiscard]] static Expected<std::unique_ptr<RadioGroup>>
    create(core::UiContext& context, const render::TextShaper& shaper, CheckStyle style,
           std::span<const std::string> options);

    /// For create() only (passkey).
    RadioGroup(ConstructionKey key, core::UiContext& context, CheckStyle style,
               std::vector<Option> options);

    [[nodiscard]] std::size_t selected() const noexcept { return m_selected; }

    [[nodiscard]] std::size_t optionCount() const noexcept { return m_options.size(); }

    /// Does not call onChange. Precondition: `index < optionCount()`.
    void select(std::size_t index);

    /// Called with the new index when the user selects another option, on the UI thread.
    void setOnChange(std::function<void(std::size_t)> onChange);

    /// Where an option is (from the last layout). Precondition: `index < optionCount()`.
    [[nodiscard]] foundation::Rect optionBounds(std::size_t index) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    [[nodiscard]] std::optional<std::size_t> optionAt(foundation::Point position) const;
    /// Selects for the user: calls onChange if it is another option.
    void choose(std::size_t index);
    void hover(std::optional<std::size_t> option);
    [[nodiscard]] core::Reply onNavigate(core::NavigationDirection direction);

    CheckStyle m_style;
    std::vector<Option> m_options;
    std::function<void(std::size_t)> m_onChange;
    std::size_t m_selected = 0;
    std::optional<std::size_t> m_hovered;
    std::optional<std::size_t> m_pressed;
    bool m_focused = false;
};

} // namespace coil::widgets
