#include "widget_gallery.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/checkbox.hpp>
#include <coil/widgets/color_model.hpp>
#include <coil/widgets/color_picker.hpp>
#include <coil/widgets/curve.hpp>
#include <coil/widgets/curve_editor.hpp>
#include <coil/widgets/dropdown.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/notification_layer.hpp>
#include <coil/widgets/number_field.hpp>
#include <coil/widgets/number_range.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/rich_label.hpp>
#include <coil/widgets/scroll_view.hpp>
#include <coil/widgets/slider.hpp>
#include <coil/widgets/table_view.hpp>
#include <coil/widgets/text_field.hpp>
#include <coil/widgets/theme.hpp>
#include <coil/widgets/tooltip_layer.hpp>
#include <coil/widgets/widget_inspector.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace widget_gallery {

namespace {

using coil::foundation::Expected;

void writeToStderr(std::string_view text) noexcept {
    // A failed write to stderr cannot be reported anywhere, so its result is deliberately unused.
    static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
}

/// Prints "widget_gallery: <Code>[: <message>]" to stderr. Cannot throw.
void reportError(const coil::Error& error) noexcept {
    writeToStderr("widget_gallery: ");
    writeToStderr(coil::foundation::toString(error.code()));
    if (!error.message().empty()) {
        writeToStderr(": ");
        writeToStderr(error.message());
    }
    writeToStderr("\n");
}

/// The loop body: quits on a close request, hands window events and input to the window, renders
/// when a frame is due and waits as long as the scheduler allows.
class Loop final : public coil::platform::AppDelegate {
public:
    Loop(coil::platform::InputSource& input, coil::platform::FrameScheduler& scheduler,
         coil::core::UiWindow& ui, coil::widgets::TooltipLayer& tooltips,
         coil::widgets::WidgetInspector& inspector)
        : m_input{&input}
        , m_scheduler{&scheduler}
        , m_ui{&ui}
        , m_tooltips{&tooltips}
        , m_inspector{&inspector} {}

    [[nodiscard]] Expected<coil::platform::IterationResult>
    iterate(std::span<const coil::platform::WindowEvent> events) override {
        for (const coil::platform::WindowEvent& event : events) {
            if (const auto* close = std::get_if<coil::platform::CloseRequested>(&event);
                close != nullptr && close->window == m_ui->window()) {
                return coil::platform::IterationResult{.wait = std::nullopt, .quit = true};
            }
            m_ui->handleWindowEvent(event);
        }
        for (const coil::platform::RawInputEvent& raw : m_input->pollInput()) {
            const auto* const press = std::get_if<coil::platform::KeyPressed>(&raw);
            if (press != nullptr && press->key == coil::platform::Key::F12) {
                m_inspector->setOpen(!m_inspector->isOpen());
            } else {
                m_ui->handleInput(raw);
            }
        }
        if (const Expected<void> shown = m_inspector->follow(); !shown) {
            return std::unexpected{shown.error()};
        }
        m_tooltips->follow(m_ui->router());
        if (m_scheduler->frameDue()) {
            if (Expected<void> rendered = m_ui->renderFrame(); !rendered) {
                return std::unexpected{rendered.error()};
            }
        }
        return coil::platform::IterationResult{.wait = m_scheduler->waitBudget(), .quit = false};
    }

private:
    coil::platform::InputSource* m_input;
    coil::platform::FrameScheduler* m_scheduler;
    coil::core::UiWindow* m_ui;
    coil::widgets::TooltipLayer* m_tooltips;
    coil::widgets::WidgetInspector* m_inspector;
};

/// Makes widgets and puts them into their parents. Keeps the first error, so that the gallery
/// reads as a list of widgets and is checked once.
class Builder {
public:
    Builder(coil::core::UiContext& context, const AppServices& services)
        : m_context{&context}
        , m_services{&services}
        , m_theme{.font = services.font, .fontSize = kUiFontSize} {}

    [[nodiscard]] const coil::widgets::Theme& theme() const { return m_theme; }

    [[nodiscard]] const std::optional<coil::Error>& failure() const { return m_failure; }

    /// Adds what `made` holds to `parent`, then hands it to `setUp`.
    template <typename W, typename SetUp>
    void add(coil::core::Widget& parent, Expected<std::unique_ptr<W>> made, SetUp setUp) {
        if (made) {
            setUp(parent.addChild(std::move(*made)));
        } else if (!m_failure) {
            m_failure = made.error();
        }
    }

    template <typename W>
    void add(coil::core::Widget& parent, Expected<std::unique_ptr<W>> made) {
        add(parent, std::move(made), [](W&) {});
    }

    void check(const Expected<void>& done) {
        if (!done && !m_failure) {
            m_failure = done.error();
        }
    }

    /// Starts a row of the gallery with its name, and returns the panel its widgets go into.
    coil::widgets::LinearPanel& row(coil::widgets::GridPanel& grid, std::string name) {
        add(grid, label(std::move(name), m_theme.dimTextStyle()));
        return grid.addChild(coil::widgets::makeRow(
            *m_context,
            {.spacing = m_theme.spacing, .crossAxis = coil::layout::CrossAxisAlignment::Center}));
    }

    /// Lets `widget` take what its row has left.
    void fill(coil::core::Widget& widget) {
        check(widget.setModifiers(coil::layout::ModifierChain{}.then(coil::layout::weight(1.0F))));
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::Label>>
    label(std::string text, coil::widgets::TextStyle style) const {
        return coil::widgets::Label::create(*m_context, *m_services->shaper, style,
                                            std::move(text));
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::RichLabel>>
    richLabel(std::string_view markup, coil::widgets::RichStyles styles) const {
        return coil::widgets::RichLabel::create(*m_context, *m_services->shaper,
                                                m_theme.textStyle(), std::move(styles), markup);
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::Button>>
    button(std::string text, const coil::widgets::ButtonStyle& style) const {
        return coil::widgets::Button::create(*m_context, *m_services->shaper, style,
                                             std::move(text));
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::Checkbox>>
    checkbox(std::string text) const {
        return coil::widgets::Checkbox::create(*m_context, *m_services->shaper,
                                               m_theme.checkStyle(), std::move(text));
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::TextField>>
    textField(std::string_view text) const {
        return coil::widgets::TextField::create(
            *m_context, *m_services->shaper, m_services->clipboard, m_theme.textFieldStyle(), text);
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::TextField>>
    notesField(std::size_t rows) const {
        return coil::widgets::TextField::createMultiLine(
            *m_context, *m_services->shaper, m_services->clipboard, m_theme.textFieldStyle(), rows);
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::NumberField>>
    numberField(const coil::widgets::NumberFieldOptions& options) const {
        return coil::widgets::NumberField::create(*m_context, *m_services->shaper,
                                                  m_services->clipboard, m_theme.textFieldStyle(),
                                                  options);
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::VectorField>>
    vectorField(std::span<const coil::widgets::NumberFieldOptions> parts) const {
        return coil::widgets::VectorField::create(*m_context, *m_services->shaper,
                                                  m_services->clipboard, m_theme.textFieldStyle(),
                                                  parts);
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::RadioGroup>>
    radioGroup(std::span<const std::string> options) const {
        return coil::widgets::RadioGroup::create(*m_context, *m_services->shaper,
                                                 m_theme.checkStyle(), options);
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::ColorField>>
    colorField(coil::render::Color color, bool hasAlpha) const {
        return coil::widgets::ColorField::create(*m_context, *m_services->shaper,
                                                 m_services->clipboard, m_theme.colorFieldStyle(),
                                                 color, hasAlpha);
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::Dropdown>>
    dropdown(std::vector<std::string> options, std::size_t selected) const {
        return coil::widgets::Dropdown::create(
            *m_context, *m_services->shaper, m_theme.dropdownStyle(), std::move(options), selected);
    }

    [[nodiscard]] std::unique_ptr<coil::widgets::CurveEditor>
    curveEditor(coil::widgets::Curve curve) const {
        return std::make_unique<coil::widgets::CurveEditor>(
            *m_context, *m_services->shaper, std::move(curve), m_theme.curveEditorStyle());
    }

    [[nodiscard]] Expected<std::unique_ptr<coil::widgets::TableView>>
    table(std::vector<coil::widgets::TableColumn> columns,
          coil::widgets::TableSource source) const {
        return coil::widgets::TableView::create(
            *m_context, *m_services->shaper, std::move(columns), std::move(source),
            coil::widgets::SelectionMode::Multiple, m_theme.tableStyle());
    }

    /// Makes the text of a table's cell, for as long as the widgets exist.
    [[nodiscard]] std::function<std::unique_ptr<coil::core::Widget>(std::string)>
    cellMaker() const {
        return [context = m_context, shaper = m_services->shaper, style = m_theme.textStyle()](
                   std::string text) -> std::unique_ptr<coil::core::Widget> {
            auto made = coil::widgets::Label::create(*context, *shaper, style, std::move(text));
            if (!made) {
                return nullptr;
            }
            (*made)->setFlow(coil::render::TextFlow::Ellipsis);
            return std::move(*made);
        };
    }

    [[nodiscard]] coil::core::UiContext& context() const { return *m_context; }

private:
    coil::core::UiContext* m_context;
    const AppServices* m_services;
    coil::widgets::Theme m_theme;
    std::optional<coil::Error> m_failure;
};

/// Takes a line about what the user did.
using Report = std::function<void(const std::string&)>;

void addButtons(Builder& build, coil::widgets::GridPanel& grid, const Report& report) {
    using coil::widgets::Button;
    auto& row = build.row(grid, "Button");
    build.add(row, build.button("Plain", build.theme().buttonStyle()), [&report](Button& button) {
        button.setTooltip("A button for anything");
        button.setOnClick([report] { report("Plain was clicked"); });
    });
    build.add(row, build.button("Primary", build.theme().primaryButtonStyle()),
              [&report](Button& button) {
                  button.setOnClick([report] { report("Primary was clicked"); });
              });
    build.add(row, build.button("Disabled", build.theme().buttonStyle()),
              [](Button& button) { button.setEnabled(false); });
}

void addChoices(Builder& build, coil::widgets::GridPanel& grid, const Report& report) {
    using coil::widgets::Checkbox;
    using coil::widgets::CheckState;
    auto& checks = build.row(grid, "Checkbox");
    build.add(checks, build.checkbox("Snap"), [&report](Checkbox& box) {
        box.setOnChange([report](bool checked) { report(checked ? "Snap is on" : "Snap is off"); });
    });
    build.add(checks, build.checkbox("Several values"),
              [](Checkbox& box) { box.setState(CheckState::Mixed); });
    build.add(checks, build.checkbox("Disabled"), [](Checkbox& box) {
        box.setChecked(true);
        box.setEnabled(false);
    });
    static constexpr std::array kBlends{"Add", "Multiply", "Mix"};
    const std::vector<std::string> blends{kBlends.begin(), kBlends.end()};
    build.add(build.row(grid, "Radio group"), build.radioGroup(blends),
              [&report](coil::widgets::RadioGroup& group) {
                  group.setOnChange([report](std::size_t index) {
                      report(std::format("Blend is {}", kBlends.at(index)));
                  });
              });
}

void addLabels(Builder& build, coil::widgets::GridPanel& grid) {
    using coil::render::TextFlow;
    const std::string text = "A label goes on in the next line where its text is wider than its "
                             "room, or ends in an ellipsis. Make the window narrower to see both.";
    for (const TextFlow flow : {TextFlow::Wrap, TextFlow::Ellipsis}) {
        build.add(build.row(grid, flow == TextFlow::Wrap ? "Wrapped" : "Cut"),
                  build.label(text, build.theme().textStyle()),
                  [&build, flow](coil::widgets::Label& label) {
                      label.setFlow(flow);
                      build.fill(label);
                  });
    }
    coil::widgets::TextStyle key = build.theme().textStyle();
    key.color = coil::render::Color::fromHex(0xF2C230FFU);
    coil::widgets::TextStyle node = build.theme().textStyle();
    node.color = coil::render::Color::fromHex(0x8AB4F8FFU);
    constexpr float kLarger = 1.3F;
    node.size *= kLarger;
    build.add(
        build.row(grid, "Rich text"),
        build.richLabel("Press <key>Cmd+E</> to export the <node>selected node</> as a "
                        "picture, or <dim>drag it onto the desktop</>.",
                        {{"key", key}, {"node", node}, {"dim", build.theme().dimTextStyle()}}),
        [&build](coil::widgets::RichLabel& label) { build.fill(label); });
}

void addText(Builder& build, coil::widgets::GridPanel& grid, const Report& report) {
    using coil::widgets::TextField;
    build.add(build.row(grid, "Text field"), build.textField(""),
              [&build, &report](TextField& field) {
                  build.check(field.setPlaceholder("Name of the material"));
                  build.fill(field);
                  field.setOnCommit([report](const std::string& text) {
                      report(std::format("Name is \"{}\"", text));
                  });
              });
    build.add(build.row(grid, "With a rule"), build.textField("no_spaces"),
              [&build](TextField& field) {
                  build.fill(field);
                  field.setTooltip("Spaces are not accepted");
                  field.setOnChange([&field](const std::string& text) {
                      field.setValid(!text.empty() && !text.contains(' '));
                  });
              });
    constexpr std::size_t kNoteRows = 3;
    build.add(build.row(grid, "Several lines"), build.notesField(kNoteRows),
              [&build, &report](TextField& field) {
                  build.check(field.setPlaceholder("Notes about the material"));
                  build.fill(field);
                  field.setOnCommit([report](const std::string& text) {
                      const auto lines = std::ranges::count(text, '\n') + 1;
                      report(std::format("Notes are {} line{}", lines, lines == 1 ? "" : "s"));
                  });
              });
}

void addNumbers(Builder& build, coil::widgets::GridPanel& grid, const Report& report) {
    using coil::render::Color;
    using coil::widgets::NumberField;
    using coil::widgets::NumberFieldOptions;
    using coil::widgets::ProgressBar;
    using coil::widgets::Slider;
    constexpr coil::widgets::NumberRange kPercent{.min = 0.0, .max = 100.0};
    constexpr double kStart = 40.0;
    auto& linked = build.row(grid, "Slider");
    Slider& slider = linked.addChild(
        std::make_unique<Slider>(build.context(), kPercent, kStart, build.theme().sliderStyle()));
    build.fill(slider);
    ProgressBar& progress = build.row(grid, "Progress bar")
                                .addChild(std::make_unique<ProgressBar>(
                                    build.context(), build.theme().progressBarStyle()));
    build.fill(progress);
    progress.setFraction(static_cast<float>(kStart / kPercent.max));
    build.add(linked,
              build.numberField({.range = kPercent,
                                 .value = kStart,
                                 .decimals = 1,
                                 .dragStep = 0.5,
                                 .label = "%",
                                 .labelColor = {}}),
              [&](NumberField& number) {
                  const auto show = [&progress](double value) {
                      progress.setFraction(static_cast<float>(value / kPercent.max));
                  };
                  slider.setOnChange([&number, show](double value) {
                      number.setValue(value);
                      show(value);
                  });
                  number.setOnChange([&slider, show](double value) {
                      slider.setValue(value);
                      show(value);
                  });
                  const auto done = [report](double value) {
                      report(std::format("Amount is {:.1f} %", value));
                  };
                  slider.setOnCommit(done);
                  number.setOnCommit(done);
              });
    const std::array parts{
        NumberFieldOptions{.value = 1.0, .label = "X", .labelColor = Color::fromHex(0xC62828FFU)},
        NumberFieldOptions{.value = -2.5, .label = "Y", .labelColor = Color::fromHex(0x2E7D32FFU)},
        NumberFieldOptions{.value = 0.0, .label = "Z", .labelColor = Color::fromHex(0x1565C0FFU)}};
    build.add(build.row(grid, "Vector field"), build.vectorField(parts),
              [&build, &report](coil::widgets::VectorField& vector) {
                  build.fill(vector);
                  vector.setOnCommit([report](const std::vector<double>& values) {
                      report(std::format("Location is {:.2f}, {:.2f}, {:.2f}", values.at(0),
                                         values.at(1), values.at(2)));
                  });
              });
}

/// A curve, and what its selected key does up to the next one.
void addCurve(Builder& build, coil::widgets::GridPanel& grid, const Report& report) {
    using coil::widgets::Button;
    using coil::widgets::Curve;
    using coil::widgets::CurveEditor;
    using coil::widgets::CurveKey;
    using coil::widgets::CurveShape;
    auto& row = build.row(grid, "Curve");
    CurveEditor& editor = row.addChild(build.curveEditor(Curve{
        {{.x = 0.0, .y = 0.0}, {.x = 1.0, .y = 8.0}, {.x = 2.5, .y = 3.0}, {.x = 4.0, .y = 5.0}}}));
    build.fill(editor);
    editor.setTooltip("Press the line to add a key; the wheel zooms");
    editor.setOnCommit([report](const Curve& curve) {
        report(std::format("The curve has {} keys", curve.keys().size()));
    });
    auto& shapes = row.addChild(coil::widgets::makeColumn(build.context(), {.spacing = 4.0F}));
    const std::array choices{std::pair{"Stepped", CurveShape::Stepped},
                             std::pair{"Straight", CurveShape::Straight},
                             std::pair{"Smooth", CurveShape::Smooth}};
    for (const auto& choice : choices) {
        build.add(shapes, build.button(choice.first, build.theme().buttonStyle()),
                  [&editor, &report, &choice](Button& button) {
                      button.setOnClick([&editor, report, choice] {
                          const std::optional<std::size_t> selected = editor.selected();
                          if (!selected) {
                              report("Select a key of the curve first");
                              return;
                          }
                          Curve curve = editor.curve();
                          CurveKey key = curve.keys().at(*selected);
                          key.shape = choice.second;
                          key.slope.reset();
                          curve.set(*selected, key);
                          editor.setCurve(std::move(curve));
                          report(std::format("Key {} is {}", *selected + 1, choice.first));
                      });
                  });
    }
}

/// Their pickers go into `root`, over everything.
void addColors(Builder& build, coil::widgets::GridPanel& grid, coil::core::Widget& root,
               const Report& report) {
    using coil::render::Color;
    auto& row = build.row(grid, "Color");
    for (const bool hasAlpha : {false, true}) {
        build.add(row,
                  build.colorField(Color::fromHex(hasAlpha ? 0x8AB4F880U : 0xF2C230FFU), hasAlpha),
                  [&](coil::widgets::ColorField& field) {
                      field.setTooltip(hasAlpha ? "A colour with alpha" : "A colour");
                      field.setOnCommit([report, hasAlpha](Color color) {
                          report(std::format("{} is {}", hasAlpha ? "Glass" : "Paint",
                                             coil::widgets::hexOf(color, hasAlpha)));
                      });
                      root.addChild(field.takePopup());
                  });
    }
}

/// How large everything in `all` is. Its list goes into `root`.
void addSize(Builder& build, coil::widgets::GridPanel& grid, coil::widgets::ScaleBox& all,
             coil::core::Widget& root) {
    static constexpr std::array kPercents{75, 100, 125, 150, 200};
    std::vector<std::string> names;
    names.reserve(kPercents.size());
    for (const int percent : kPercents) {
        names.push_back(std::format("{} %", percent));
    }
    build.add(build.row(grid, "Interface size"), build.dropdown(std::move(names), 1),
              [&](coil::widgets::Dropdown& dropdown) {
                  dropdown.setOnSelect([&all](std::size_t index) {
                      all.setScale(static_cast<float>(kPercents.at(index)) / 100.0F);
                  });
                  root.addChild(dropdown.takePopup());
              });
}

void addNotifications(Builder& build, coil::widgets::GridPanel& grid,
                      coil::widgets::NotificationLayer& layer, const Report& report) {
    using coil::widgets::Button;
    using coil::widgets::Notification;
    using coil::widgets::NotificationKind;
    auto& row = build.row(grid, "Notification");
    const std::vector<std::pair<std::string, Notification>> all{
        {"Success",
         {.kind = NotificationKind::Success,
          .text = "The material was saved",
          .action = {},
          .onAction = {}}},
        {"Warning",
         {.kind = NotificationKind::Warning,
          .text = "Two textures are larger than the graphics card likes, so they will be made "
                  "smaller",
          .action = "Keep their size",
          .onAction = [report] { report("The size is kept"); }}},
        {"Error",
         {.kind = NotificationKind::Error,
          .text = "The disk is full",
          .stays = true,
          .action = {},
          .onAction = {}}}};
    for (const std::pair<std::string, Notification>& each : all) {
        build.add(row, build.button(each.first, build.theme().buttonStyle()), [&](Button& button) {
            button.setOnClick([&layer, what = each.second, report] {
                report(layer.notify(what).has_value() ? "Look at the corner"
                                                      : "The font cannot show it");
            });
        });
    }
}

/// What the table shows: a row is worked out when it is asked for.
struct Asset {
    std::string_view kind;
    std::size_t number;
    std::size_t kilobytes;
};

constexpr std::size_t kAssets = 100'000;

Asset assetAt(std::size_t number) {
    static constexpr std::array<std::string_view, 4> kKinds{"Texture", "Mesh", "Material", "Sound"};
    constexpr std::size_t kStep = 7919; // A prime, so that the sizes look mixed.
    return {.kind = kKinds.at(number % kKinds.size()),
            .number = number,
            .kilobytes = 1 + ((number * kStep) % 10'000)};
}

/// The order of the table's rows: the number of the asset in each.
std::vector<std::size_t> orderOf(coil::widgets::TableSort sort) {
    std::vector<std::size_t> order(kAssets);
    std::ranges::iota(order, 0U);
    if (sort.column == 1) {
        std::ranges::stable_sort(order, {}, [](std::size_t n) { return assetAt(n).kind; });
    } else if (sort.column == 2) {
        std::ranges::stable_sort(order, {}, [](std::size_t n) { return assetAt(n).kilobytes; });
    }
    if (sort.descending) {
        std::ranges::reverse(order);
    }
    return order;
}

void addTable(Builder& build, coil::widgets::GridPanel& grid, const Report& report) {
    using coil::widgets::TableView;
    const auto order = std::make_shared<std::vector<std::size_t>>(orderOf({}));
    const auto idOf = [order](std::size_t row) {
        return coil::widgets::ItemId{.value = order->at(row)};
    };
    const auto nameOf = [order](std::size_t row) {
        return std::format("{} {}", assetAt(order->at(row)).kind, order->at(row));
    };
    const auto cell = [order, nameOf, maker = build.cellMaker()](std::size_t row,
                                                                 std::size_t column) {
        const Asset asset = assetAt(order->at(row));
        switch (column) {
        case 0:
            return maker(nameOf(row));
        case 1:
            return maker(std::string{asset.kind});
        default:
            return maker(std::format("{} kB", asset.kilobytes));
        }
    };
    build.add(
        build.row(grid, "Table"),
        build.table(
            {{.title = "Name", .width = 180.0F},
             {.title = "Kind", .width = 100.0F},
             {.title = "Size", .width = 100.0F}},
            {.count = [order] { return order->size(); }, .id = idOf, .make = cell, .name = nameOf}),
        [&](TableView& table) {
            constexpr coil::foundation::Size kLeast{.width = 0.0F, .height = 200.0F};
            constexpr coil::foundation::Size kMost{.width = 4000.0F, .height = 200.0F};
            build.check(table.setModifiers(coil::layout::ModifierChain{}
                                               .then(coil::layout::weight(1.0F))
                                               .then(coil::layout::minSize(kLeast))
                                               .then(coil::layout::maxSize(kMost))));
            table.setSort(coil::widgets::TableSort{});
            table.setOnSort([&table, order](coil::widgets::TableSort sort) {
                *order = orderOf(sort);
                table.rows().refresh();
            });
            table.rows().setOnSelect([&table, report] {
                report(std::format("{} of {} assets selected",
                                   table.rows().selection().ids().size(), kAssets));
            });
        });
}

/// The widget tree, and its tooltips.
struct Tree {
    std::unique_ptr<coil::widgets::ScaleBox> root;
    coil::widgets::TooltipLayer* tooltips = nullptr; ///< Owned by `root`.
    coil::widgets::WidgetInspector* inspector = nullptr;
};

/// The rows in a scroll view, over a line for reports.
Expected<Tree> buildTree(coil::core::UiContext& context, const AppServices& services) {
    Builder build{context, services};
    const coil::widgets::Theme& theme = build.theme();
    Tree tree{.root = std::make_unique<coil::widgets::ScaleBox>(
                  context, coil::widgets::PanelStyle{.background = theme.panel, .border = {}})};
    auto& layers = tree.root->addChild(std::make_unique<coil::widgets::Panel>(context));
    auto& rows = layers.addChild(coil::widgets::makeColumn(
        context, {.crossAxis = coil::layout::CrossAxisAlignment::Stretch}));
    auto& scroll = rows.addChild(std::make_unique<coil::widgets::ScrollView>(
        context, coil::widgets::ScrollViewStyle{.bar = theme.scrollBarStyle()}));
    build.fill(scroll);
    auto& bar = rows.addChild(std::make_unique<coil::widgets::Panel>(
        context, coil::widgets::PanelStyle{.background = theme.canvas, .border = {}}));
    coil::widgets::Label* line = nullptr;
    build.add(bar, build.label("F12 shows how it is made", theme.dimTextStyle()),
              [&build, &line](coil::widgets::Label& label) {
                  line = &label;
                  build.check(
                      label.setModifiers(coil::layout::ModifierChain{}.then(coil::layout::padding(
                          {.left = 16.0F, .top = 6.0F, .right = 16.0F, .bottom = 6.0F}))));
              });
    const Report report = [line](const std::string& text) {
        // Every text is made here, from words and numbers that the font can show.
        const bool shown = line != nullptr && line->setText(text).has_value();
        COIL_EXPECTS(shown);
    };

    auto grid = coil::widgets::GridPanel::create(
        context,
        {.columns = {coil::widgets::GridColumn::content(), coil::widgets::GridColumn::share(1.0F)},
         .columnSpacing = 24.0F,
         .rowSpacing = 16.0F});
    if (!grid) {
        return std::unexpected{grid.error()};
    }
    build.check((*grid)->setModifiers(coil::layout::ModifierChain{}.then(coil::layout::padding(
        coil::foundation::Insets{.left = 20.0F, .top = 20.0F, .right = 20.0F, .bottom = 20.0F}))));
    addButtons(build, **grid, report);
    addSize(build, **grid, *tree.root, layers);
    addChoices(build, **grid, report);
    addLabels(build, **grid);
    addText(build, **grid, report);
    addNumbers(build, **grid, report);
    addColors(build, **grid, layers, report);
    addCurve(build, **grid, report);
    auto notifications = std::make_unique<coil::widgets::NotificationLayer>(
        context, *services.shaper, *services.clock, theme.notificationStyle());
    addNotifications(build, **grid, *notifications, report);
    addTable(build, **grid, report);
    layers.addChild(std::move(notifications));
    scroll.setContent(std::move(*grid));
    build.add(
        layers,
        coil::widgets::WidgetInspector::create(context, *services.shaper, theme.inspectorStyle()),
        [&tree](coil::widgets::WidgetInspector& made) { tree.inspector = &made; });
    tree.tooltips = &layers.addChild(std::make_unique<coil::widgets::TooltipLayer>(
        context, *services.shaper, *services.clock, theme.tooltipStyle()));
    if (build.failure()) {
        return std::unexpected{*build.failure()};
    }
    return tree;
}

/// Runs the gallery in `window` until the user closes it. Returns the error that ended it, if any.
Expected<void> runInWindow(const AppServices& services, WindowRendering& rendering,
                           coil::platform::WindowId window) {
    coil::core::UiContext context;
    coil::platform::FrameScheduler scheduler{*services.clock, kFrameInterval};
    context.setFrameScheduler(&scheduler);
    Expected<Tree> tree = buildTree(context, services);
    if (!tree) {
        return std::unexpected{tree.error()};
    }
    Expected<std::unique_ptr<coil::core::UiWindow>> ui =
        coil::core::UiWindow::create(context, *services.windows, rendering.renderer(), window,
                                     std::move(tree->root), rendering.presentation());
    if (!ui) {
        return std::unexpected{ui.error()};
    }
    const coil::automation::ScopedWindow seen{services.automation, **ui, "main"};
    Loop loop{*services.input, scheduler, **ui, *tree->tooltips, *tree->inspector};
    coil::platform::OwnLoopRunner runner{*services.windows};
    return runner.run(loop);
}

} // namespace

int runWidgetGallery(const AppServices& services, const RenderingFactory& rendering) {
    const Expected<coil::platform::WindowId> window = services.windows->createWindow(
        {.title = std::string{kTitle}, .size = kSize, .resizable = true});
    if (!window) {
        reportError(window.error());
        return 1;
    }
    Expected<std::unique_ptr<WindowRendering>> made = rendering(*window);
    Expected<void> ran = made ? Expected<void>{} : std::unexpected{made.error()};
    if (made) {
        ran = runInWindow(services, **made, *window);
        made->reset(); // The renderer (and a GL context) go before the window.
    }
    const Expected<void> destroyed = services.windows->destroyWindow(*window);
    if (!ran || !destroyed) {
        reportError(ran ? destroyed.error() : ran.error());
        return 1;
    }
    return 0;
}

} // namespace widget_gallery
