#include <coil/core/drag.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/render/color.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/asset_field.hpp>
#include <coil/widgets/checkbox.hpp>
#include <coil/widgets/color_picker.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/dropdown.hpp>
#include <coil/widgets/expander.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/number_field.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/text_field.hpp>

#include <cstddef>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

using foundation::Expected;

/// `numbers` as a value that cannot be changed is shown.
std::string textOf(const std::vector<double>& numbers) {
    std::string text;
    for (const double number : numbers) {
        text += std::format("{}{:.2f}", text.empty() ? "" : ", ", number);
    }
    return text;
}

/// Shows `text` in `widget`, or says over it why it cannot.
template <typename W>
void show(W& widget, const std::string& text) {
    const bool shown = widget.setText(text).has_value();
    widget.setTooltip(shown ? "" : "The font cannot show this value");
}

} // namespace

/// Makes the widget of each kind of property, and connects it. The properties are the panel's own
/// copies, which stay where they are until it shows others: what is connected points to them.
class DetailsPanel::Builder {
public:
    using Made = Expected<std::unique_ptr<core::Widget>>;

    Builder(DetailsPanel& panel, const Property& property)
        : m_panel{&panel}
        , m_name{&property.name} {}

    Made operator()(const BoolProperty& property) {
        auto box =
            Checkbox::create(m_panel->context(), *m_panel->m_shaper, m_panel->m_style.check, {});
        if (!box) {
            return std::unexpected{box.error()};
        }
        Checkbox& made = **box;
        made.setEnabled(static_cast<bool>(property.set));
        made.setOnChange(changing(property.set));
        read([&made, from = &property] { made.setChecked(from->get()); });
        return std::move(*box);
    }

    Made operator()(const NumberProperty& property) {
        if (!property.set) {
            return shown([from = &property] { return textOf({from->get()}); });
        }
        auto field =
            NumberField::create(m_panel->context(), *m_panel->m_shaper, m_panel->m_clipboard,
                                m_panel->m_style.field, property.options);
        if (!field) {
            return std::unexpected{field.error()};
        }
        NumberField& made = **field;
        made.setOnChange(writing(property.set));
        made.setOnCommit([commit = committing()](double) { commit(); });
        read([&made, from = &property] {
            made.setValue(from->get());
            made.setMixed(from->mixed && from->mixed());
        });
        return std::move(*field);
    }

    Made operator()(const VectorProperty& property) {
        if (!property.set && !property.setPart) {
            return shown([from = &property] { return textOf(from->get()); });
        }
        auto field =
            VectorField::create(m_panel->context(), *m_panel->m_shaper, m_panel->m_clipboard,
                                m_panel->m_style.field, property.parts);
        if (!field) {
            return std::unexpected{field.error()};
        }
        VectorField& made = **field;
        if (property.setPart) {
            made.setOnPartChange(
                [panel = m_panel, from = &property](std::size_t index, double value) {
                    from->setPart(index, value);
                    panel->refresh();
                });
        } else {
            made.setOnChange(writing(property.set));
        }
        made.setOnCommit([commit = committing()](const std::vector<double>&) { commit(); });
        read([&made, from = &property, count = property.parts.size()] {
            made.setValues(from->get());
            std::vector<bool> mixed = from->mixed ? from->mixed() : std::vector<bool>{};
            mixed.resize(count, false);
            made.setMixed(mixed);
        });
        return std::move(*field);
    }

    Made operator()(const TextProperty& property) {
        if (!property.set) {
            return shown([from = &property] { return from->get(); });
        }
        auto field = TextField::create(m_panel->context(), *m_panel->m_shaper, m_panel->m_clipboard,
                                       m_panel->m_style.field);
        if (!field) {
            return std::unexpected{field.error()};
        }
        TextField& made = **field;
        made.setOnCommit(changing(property.set));
        read([&made, from = &property] {
            if (const std::string text = from->get(); !made.isFocused() && text != made.text()) {
                show(made, text);
            }
        });
        return std::move(*field);
    }

    Made operator()(const ColorProperty& property) {
        const bool isFixed = !property.set;
        auto field =
            ColorField::create(m_panel->context(), *m_panel->m_shaper, m_panel->m_clipboard,
                               m_panel->m_style.color, property.get(), property.hasAlpha);
        if (!field) {
            return std::unexpected{field.error()};
        }
        ColorField& made = **field;
        made.setEnabled(!isFixed);
        made.setOnChange(writing(property.set));
        made.setOnCommit([commit = committing()](render::Color) { commit(); });
        read([&made, from = &property] { made.setColor(from->get()); });
        m_panel->m_openPopups.push_back(m_panel->m_popups->addChild(made.takePopup()).handle());
        return std::move(*field);
    }

    Made operator()(const ChoiceProperty& property) {
        if (!property.set) {
            return shown([from = &property] { return from->options.at(from->get()); });
        }
        auto dropdown = Dropdown::create(m_panel->context(), *m_panel->m_shaper,
                                         m_panel->m_style.dropdown, property.options);
        if (!dropdown) {
            return std::unexpected{dropdown.error()};
        }
        Dropdown& made = **dropdown;
        made.setOnSelect(changing(property.set));
        read([&made, from = &property] { made.setSelected(from->get()); });
        m_panel->m_openPopups.push_back(m_panel->m_popups->addChild(made.takePopup()).handle());
        return std::move(*dropdown);
    }

    Made operator()(const AssetProperty& property) {
        auto field = std::make_unique<AssetField>(m_panel->context(), *m_panel->m_shaper,
                                                  m_panel->m_style.asset);
        AssetField& made = *field;
        if (property.set) {
            made.setAccepts([from = &property](const core::DragPayload& payload) {
                return !from->accepts || from->accepts(payload);
            });
            made.setOnDrop(changing(property.set));
        }
        if (property.clear) {
            made.setOnClear([panel = m_panel, name = m_name, from = &property] {
                from->clear();
                panel->refresh();
                panel->commit(*name);
            });
        }
        read([&made, from = &property] { made.setShown(from->get()); });
        return field;
    }

    Made operator()(const CustomProperty& property) {
        const CustomEditing editing{.changed = [panel = m_panel] { panel->refresh(); },
                                    .committed = committing()};
        Made made = property.make(editing);
        if (made && property.read) {
            read([widget = made->get(), from = &property] { from->read(*widget); });
        }
        return made;
    }

private:
    /// A label with the text that `get` gives.
    template <typename Get>
    [[nodiscard]] Made shown(Get get) {
        auto label =
            Label::create(m_panel->context(), *m_panel->m_shaper, m_panel->m_style.value, get());
        if (!label) {
            return std::unexpected{label.error()};
        }
        Label& made = **label;
        made.setFlow(render::TextFlow::Ellipsis);
        read([&made, get] {
            if (const std::string text = get(); text != made.text()) {
                show(made, text);
            }
        });
        return std::move(*label);
    }

    void read(std::function<void()> reader) { m_panel->m_readers.push_back(std::move(reader)); }

    [[nodiscard]] std::function<void()> committing() const {
        return [panel = m_panel, name = m_name] { panel->commit(*name); };
    }

    /// Writes each step of an edit.
    template <typename T>
    [[nodiscard]] std::function<void(T)> writing(const std::function<void(T)>& set) const {
        return [panel = m_panel, set = &set](T value) {
            (*set)(value);
            panel->refresh();
        };
    }

    /// Writes an edit that is done at once.
    template <typename T>
    [[nodiscard]] std::function<void(const T&)>
    changing(const std::function<void(const T&)>& set) const {
        return [panel = m_panel, name = m_name, set = &set](const T& value) {
            (*set)(value);
            panel->refresh();
            panel->commit(*name);
        };
    }

    template <typename T>
    [[nodiscard]] std::function<void(T)> changing(const std::function<void(T)>& set) const {
        return [panel = m_panel, name = m_name, set = &set](T value) {
            (*set)(value);
            panel->refresh();
            panel->commit(*name);
        };
    }

    DetailsPanel* m_panel;
    const std::string* m_name;
};

DetailsPanel::DetailsPanel(core::UiContext& context, const render::TextShaper& shaper,
                           platform::Clipboard* clipboard, core::Widget& popups, DetailsStyle style)
    : LinearPanel(context, layout::Axis::Vertical,
                  {.spacing = 1.0F, .crossAxis = layout::CrossAxisAlignment::Stretch})
    , m_shaper{&shaper}
    , m_clipboard{clipboard}
    , m_popups{&popups}
    , m_style{style} {}

void DetailsPanel::clear() {
    m_readers.clear();
    while (childCount() > 0) {
        removeChild(childAt(childCount() - 1));
    }
    for (const core::WidgetHandle handle : std::exchange(m_openPopups, {})) {
        if (core::Widget* const list = context().resolve(handle); list != nullptr) {
            m_popups->removeChild(*list);
        }
    }
    m_sections.clear(); // Last: the widgets use it.
}

Expected<void> DetailsPanel::setSections(const std::vector<PropertySection>& sections) {
    clear();
    m_sections = sections;
    for (const PropertySection& section : m_sections) {
        if (Expected<void> added = addSection(section); !added) {
            clear();
            return added;
        }
    }
    refresh();
    return {};
}

Expected<void> DetailsPanel::addSection(const PropertySection& section) {
    auto expander = Expander::create(context(), *m_shaper, m_style.section, section.title);
    auto grid =
        GridPanel::create(context(), {.columns = {GridColumn::share(m_style.nameShare),
                                                  GridColumn::share(1.0F - m_style.nameShare)},
                                      .columnSpacing = m_style.spacing,
                                      .rowSpacing = m_style.spacing});
    if (!expander || !grid) {
        return std::unexpected{expander ? grid.error() : expander.error()};
    }
    if (Expected<void> padded =
            (*grid)->setModifiers(layout::ModifierChain{}.then(layout::padding(m_style.spacing)));
        !padded) {
        return padded;
    }
    for (const Property& property : section.properties) {
        if (Expected<void> added = addRow(**grid, property); !added) {
            return added;
        }
    }
    (*expander)->setContent(std::move(*grid));
    const auto [remembered, isNew] = m_expanded.try_emplace(section.title, true);
    (*expander)->setExpanded(remembered->second);
    (*expander)->setOnToggle(
        [this, title = section.title](bool expanded) { m_expanded[title] = expanded; });
    addChild(std::move(*expander));
    return {};
}

Expected<void> DetailsPanel::addRow(GridPanel& grid, const Property& property) {
    auto name = Label::create(context(), *m_shaper, m_style.name, property.name);
    if (!name) {
        return std::unexpected{name.error()};
    }
    (*name)->setFlow(render::TextFlow::Ellipsis);
    (*name)->setTooltip(property.tooltip);
    Builder::Made value = std::visit(Builder{*this, property}, property.value);
    if (!value) {
        return std::unexpected{value.error()};
    }
    if (property.isEnabled) {
        m_readers.emplace_back(
            [made = value->get(), from = &property] { made->setEnabled(from->isEnabled()); });
    }
    grid.addChild(std::move(*name));
    grid.addChild(std::move(*value));
    return {};
}

void DetailsPanel::refresh() {
    for (const std::function<void()>& reader : m_readers) {
        reader();
    }
}

void DetailsPanel::commit(const std::string& name) {
    if (m_onCommit) {
        m_onCommit(name);
    }
}

} // namespace coil::widgets
