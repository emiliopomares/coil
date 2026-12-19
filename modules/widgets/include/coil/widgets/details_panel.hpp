#pragma once

#include <coil/core/drag.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/render/color.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/asset_field.hpp>
#include <coil/widgets/checkbox.hpp>
#include <coil/widgets/color_picker.hpp>
#include <coil/widgets/dropdown.hpp>
#include <coil/widgets/expander.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/number_field.hpp>
#include <coil/widgets/panels.hpp>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

// The kinds of value a property has. `get` reads it from the app's data and `set` writes it, after
// each step of an edit. Without `set` the value is shown but cannot be changed.

struct BoolProperty {
    std::function<bool()> get;
    std::function<void(bool)> set;
};

struct NumberProperty {
    /// Its value is not used.
    NumberFieldOptions options;
    std::function<double()> get;
    std::function<void(double)> set;
    /// For several objects: whether their numbers differ, shown as a dash until it is changed,
    /// which sets them all. Empty: never.
    std::function<bool()> mixed;
};

/// Several numbers, e.g. X, Y and Z.
struct VectorProperty {
    std::vector<NumberFieldOptions> parts;
    /// As many numbers as there are parts.
    std::function<std::vector<double>()> get;
    std::function<void(const std::vector<double>&)> set;
    /// For several objects: which parts differ among them (as many flags as parts), each shown as
    /// a dash until it is changed. Empty: none.
    std::function<std::vector<bool>()> mixed;
    /// For several objects: sets one part, by index, leaving the others as each has them. Used in
    /// place of `set` when there is one; with neither, the value is only shown.
    std::function<void(std::size_t, double)> setPart;
};

/// Set when it is committed, not while it is typed.
struct TextProperty {
    std::function<std::string()> get;
    std::function<void(const std::string&)> set;
};

struct ColorProperty {
    bool hasAlpha = false;
    std::function<render::Color()> get;
    std::function<void(render::Color)> set;
};

/// One of some options, by index.
struct ChoiceProperty {
    std::vector<std::string> options;
    std::function<std::size_t()> get;
    std::function<void(std::size_t)> set;
};

/// A reference to something of the app's, such as an asset, by name, in an AssetField that takes
/// what is dragged onto it.
struct AssetProperty {
    /// The name of what it refers to now; empty for nothing.
    std::function<std::string()> get;
    /// Whether a payload dragged over the field would do.
    std::function<bool(const core::DragPayload&)> accepts;
    /// Sets what `accepts` took. Without it nothing is taken.
    std::function<void(const core::DragPayload&)> set;
    /// Sets nothing; without it the field has no cross.
    std::function<void()> clear;
};

/// What the panel gives an editor of the app's own, to call as the user changes its value.
struct CustomEditing {
    /// After each step of an edit: the panel shows the data again.
    std::function<void()> changed;
    /// When an edit is done: the panel reports it through onCommit.
    std::function<void()> committed;
};

/// Anything else: an editor of the app's own, e.g. one the app makes for every property of a type
/// of its own. `make` builds it, and may keep `editing` to call later; `read`, if set, shows the
/// value as it is now in what `make` made, whenever the panel shows the data again.
struct CustomProperty {
    std::function<foundation::Expected<std::unique_ptr<core::Widget>>(const CustomEditing& editing)>
        make;
    std::function<void(core::Widget&)> read;
};

/// A row of a DetailsPanel.
struct Property {
    std::string name;
    std::variant<BoolProperty, NumberProperty, VectorProperty, TextProperty, ColorProperty,
                 ChoiceProperty, AssetProperty, CustomProperty>
        value;
    /// Shown over its name.
    std::string tooltip;
    /// Empty: always.
    std::function<bool()> isEnabled;
};

struct PropertySection {
    std::string title;
    std::vector<Property> properties;
};

struct DetailsStyle {
    TextStyle name;
    TextStyle value; ///< Of values that cannot be changed.
    TextFieldStyle field;
    CheckStyle check;
    DropdownStyle dropdown;
    ColorFieldStyle color;
    ExpanderStyle section;
    AssetFieldStyle asset;
    /// Between rows, and around them.
    float spacing = 6.0F;
    /// The part of the width that the names take, from 0 to 1.
    float nameShare = 0.35F;
};

/// Shows and edits the properties of something, e.g. of the selected object: a section that folds
/// for each group of them, with their names on the left and fields for their values on the right.
/// The app describes the properties; the panel makes the widgets, reads the values and writes
/// them. Put it in a ScrollView. UI thread only. Borrows the shaper, the clipboard (which may be
/// nullptr) and `popups`, a stacking widget that covers the window, for lists of choices and
/// colours; they must outlive it.
class DetailsPanel final : public LinearPanel {
public:
    DetailsPanel(core::UiContext& context, const render::TextShaper& shaper,
                 platform::Clipboard* clipboard, core::Widget& popups, DetailsStyle style);

    /// Shows `sections` in place of what it showed. Sections with the same title stay folded or
    /// unfolded. Fails, showing nothing, if a widget cannot be made. It changes the tree: call it
    /// outside event handling.
    [[nodiscard]] foundation::Expected<void>
    setSections(const std::vector<PropertySection>& sections);

    /// Reads all values again, e.g. after the data changed elsewhere. What the user is editing
    /// stays as it is. Every change made in the panel does this too.
    void refresh();

    /// The user is done with a change of the property with this name: the place to record it for
    /// undo. Runs inside event handling.
    void setOnCommit(std::function<void(const std::string&)> onCommit) {
        m_onCommit = std::move(onCommit);
    }

private:
    class Builder;

    void clear();
    [[nodiscard]] foundation::Expected<void> addSection(const PropertySection& section);
    [[nodiscard]] foundation::Expected<void> addRow(GridPanel& grid, const Property& property);
    void commit(const std::string& name);

    const render::TextShaper* m_shaper;
    platform::Clipboard* m_clipboard;
    core::Widget* m_popups;
    DetailsStyle m_style;
    std::vector<PropertySection> m_sections;      ///< What it shows.
    std::vector<std::function<void()>> m_readers; ///< Each shows a value as it is now.
    std::vector<core::WidgetHandle> m_openPopups; ///< Children of m_popups that belong to it.
    std::map<std::string, bool> m_expanded;       ///< By title.
    std::function<void(const std::string&)> m_onCommit;
};

} // namespace coil::widgets
