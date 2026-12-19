#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/number_range.hpp>
#include <coil/widgets/panels.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace coil::widgets {

struct NumberFieldOptions {
    NumberRange range;
    double value = 0.0;
    int decimals = 2; ///< Digits shown after the point.
    /// How much dragging 1 DIP changes the number. The Up and Down keys change it by the range's
    /// step, or by ten of these if there is none.
    double dragStep = 0.01;
    /// Drawn before the number, e.g. "X", beside a strip of the colour.
    std::string label;
    std::optional<render::Color> labelColor;
};

/// A number to drag or to type. Dragging to the right or left raises or lowers it; a click, or
/// typing while focused, edits it as text, which Enter or leaving the field commits. A comma counts
/// as a decimal point. Text that is no number is marked while it is typed and dropped when it is
/// committed. Up and Down change it by a step, and Escape goes back from a drag or an edit.
///
/// Calls onChange whenever the number changes, also during a drag, and onCommit when a drag, an
/// edit or a key is done with it. Automation: role TextField, value = the number, name = its label.
/// UI thread only.
class NumberField : public LineEditor {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Shows the accepted number nearest to `options.value`. Fails with InvalidArgument if the
    /// range is not valid, the value not finite, the drag step not finite and positive or the
    /// decimals not within 0..15, and as Label::create does.
    [[nodiscard]] static Expected<std::unique_ptr<NumberField>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           platform::Clipboard* clipboard, TextFieldStyle style, const NumberFieldOptions& options);

    /// For create() only (passkey).
    NumberField(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
                platform::Clipboard* clipboard, TextFieldStyle style, NumberFieldOptions options,
                render::MeasuredText label);

    [[nodiscard]] double value() const noexcept { return m_value; }

    /// Shows the accepted number nearest to `value`, without calling back. Text being typed stays
    /// until the user is done with it. Ignored during a drag. Precondition: `value` is finite.
    void setValue(double value);

    void setOnChange(std::function<void(double)> onChange);
    void setOnCommit(std::function<void(double)> onCommit);

    /// Shows a dash in place of the number, e.g. for several objects whose numbers differ, until
    /// the user changes it: a drag, a step or a number typed. That change is reported (onChange and
    /// onCommit) even if the number is the one it had. Text that is no number, or the dash left as
    /// it is, changes nothing. Automation: value "—", described "mixed values".
    void setMixed(bool mixed);

    [[nodiscard]] bool isMixed() const noexcept { return m_mixed; }

    /// Whether it is being edited as text, so that a press places the caret instead of dragging.
    [[nodiscard]] bool isEditing() const noexcept { return m_editing; }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point position) const override;

protected:
    void textChanged() override;
    void textCommitted() override;
    /// Disabling ends a drag, going back.
    void enabledChanged() override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    struct Drag {
        float x = 0.0F;     ///< Where the press was.
        double value = 0.0; ///< The number then.
        bool moved = false; ///< Past the distance that makes a press a drag.
    };

    /// Shows m_value as text.
    void showValue();
    /// Changes the number for the user: shows it, and calls onChange if it is another one.
    void change(double value);
    void commitFrom(double before);
    [[nodiscard]] bool cancelDrag();
    [[nodiscard]] core::Reply onPointer(const core::RoutedIntent& event);
    [[nodiscard]] core::Reply onKeyboard(const core::RoutedIntent& event);

    NumberFieldOptions m_options;
    render::MeasuredText m_label;
    double m_value = 0.0;
    std::function<void(double)> m_onChange;
    std::function<void(double)> m_onCommit;
    std::optional<Drag> m_drag;
    bool m_editing = false;
    bool m_mixed = false;
    /// A change from mixed is reported, and committed, even to the same number.
    bool m_unmixed = false;
};

/// Number fields side by side that make one value, e.g. X, Y and Z. UI thread only.
class VectorField : public LinearPanel {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// One field for each of `parts`. Fails with InvalidArgument if there are none, and as
    /// NumberField::create does.
    [[nodiscard]] static Expected<std::unique_ptr<VectorField>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           platform::Clipboard* clipboard, const TextFieldStyle& style,
           std::span<const NumberFieldOptions> parts, float spacing = 4.0F);

    /// For create() only (passkey).
    VectorField(ConstructionKey key, core::UiContext& context, float spacing);

    [[nodiscard]] std::vector<double> values() const;
    /// As NumberField::setValue, for each. Precondition: as many values as fields, each finite.
    void setValues(std::span<const double> values);

    /// Called with every number when one changes, and when one is committed.
    void setOnChange(std::function<void(const std::vector<double>&)> onChange);
    void setOnCommit(std::function<void(const std::vector<double>&)> onCommit);
    /// Called with the index and the number of the one that changes, before onChange: for values
    /// of several objects, whose other parts may differ.
    void setOnPartChange(std::function<void(std::size_t, double)> onPartChange);

    /// As NumberField::setMixed, for each. Precondition: as many flags as fields.
    void setMixed(const std::vector<bool>& mixed);

    /// Precondition: `index` is below the number of fields.
    [[nodiscard]] NumberField& field(std::size_t index) const { return *m_fields.at(index); }

private:
    std::vector<NumberField*> m_fields; ///< Owned as children.
    std::function<void(const std::vector<double>&)> m_onChange;
    std::function<void(const std::vector<double>&)> m_onCommit;
    std::function<void(std::size_t, double)> m_onPartChange;
};

/// The number `text` says, with a point or a comma before the decimals and spaces around it, or
/// nullopt if it says none or one that is not finite.
[[nodiscard]] std::optional<double> parseNumber(const std::string& text);

} // namespace coil::widgets
