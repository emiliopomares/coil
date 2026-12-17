#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/color_model.hpp>
#include <coil/widgets/color_picker.hpp>
#include <coil/widgets/number_field.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/popup.hpp>
#include <coil/widgets/pressable.hpp>
#include <coil/widgets/text_field.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

using foundation::Expected;
using foundation::Point;
using foundation::Rect;
using foundation::Size;
using layout::BoxConstraints;
using render::Color;
using render::CornerRadii;

constexpr Color kWhite = Color::fromHex(0xFFFFFFFFU);
constexpr Color kBlack = Color::fromHex(0x000000FFU);
constexpr float kByte = 255.0F;
constexpr float kTurn = 360.0F;

/// A grey checkerboard, to see an alpha against.
void paintChecker(render::Painter& painter, Rect area) {
    constexpr Color kLight = Color::fromHex(0x9A9A9AFFU);
    constexpr Color kDark = Color::fromHex(0x666666FFU);
    constexpr float kCell = 5.0F;
    painter.pushClip(area);
    painter.fillRect(area, kLight);
    const int columns = static_cast<int>(std::ceil(area.size.width / kCell));
    const int rows = static_cast<int>(std::ceil(area.size.height / kCell));
    for (int row = 0; row < rows; ++row) {
        for (int column = row % 2; column < columns; column += 2) {
            painter.fillRect(
                Rect{.origin = {.x = area.left() + (static_cast<float>(column) * kCell),
                                .y = area.top() + (static_cast<float>(row) * kCell)},
                     .size = {.width = kCell, .height = kCell}},
                kDark);
        }
    }
    painter.popClip();
}

/// From `from` on the left to `to` on the right.
render::Paint across(Rect area, Color from, Color to) {
    return render::LinearGradient{
        .start = area.origin,
        .end = {.x = area.right(), .y = area.top()},
        .stops = {{.offset = 0.0F, .color = from}, {.offset = 1.0F, .color = to}}};
}

Color withAlpha(Color color, float alpha) {
    color.a = alpha;
    return color;
}

/// The same but for what is lost where colours are kept in bytes.
bool nearlyEqual(Color a, Color b) {
    constexpr float kHalfStep = 0.5F / kByte;
    const auto near = [](float x, float y) { return std::abs(x - y) <= kHalfStep; };
    return near(a.r, b.r) && near(a.g, b.g) && near(a.b, b.b) && near(a.a, b.a);
}

} // namespace

/// An area or a strip whose place stands for a part of the colour.
class ColorPicker::Track final : public core::Widget {
public:
    enum class Part : std::uint8_t { Tone, Hue, Alpha };

    Track(ColorPicker& owner, Part part)
        : Widget(owner.context())
        , m_owner{&owner}
        , m_part{part} {
        setFocusable(true);
    }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override {
        const core::Intent& intent = event.intent();
        if (std::holds_alternative<core::FocusGained>(intent) ||
            std::holds_alternative<core::FocusLost>(intent)) {
            m_focused = std::holds_alternative<core::FocusGained>(intent);
            invalidate();
            return core::Reply::handled();
        }
        if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
            return move(navigate->direction);
        }
        if (std::holds_alternative<core::Cancel>(intent)) {
            const std::optional<Choice> before = std::exchange(m_before, std::nullopt);
            if (!before) {
                return core::Reply::unhandled();
            }
            m_owner->m_isDragged = false;
            m_owner->choose(*before);
            return core::Reply::handled();
        }
        return onPointer(intent);
    }

protected:
    [[nodiscard]] Size measureContent(const BoxConstraints& constraints) override {
        const ColorPickerStyle& style = m_owner->m_style;
        return constraints.constrain(
            Size{.width = style.area.width,
                 .height = m_part == Part::Tone ? style.area.height : style.stripHeight});
    }

    void paint(render::Painter& painter) const override {
        const Rect area = contentBounds();
        switch (m_part) {
        case Part::Tone:
            paintTone(painter, area);
            break;
        case Part::Hue:
            paintHue(painter, area);
            break;
        case Part::Alpha: {
            const Color color = m_owner->color();
            paintChecker(painter, area);
            painter.fillRect(area, across(area, withAlpha(color, 0.0F), withAlpha(color, 1.0F)));
            break;
        }
        }
        painter.strokeBorder(area, CornerRadii::all(0.0F), 1.0F,
                             m_focused ? m_owner->m_style.focusRing : m_owner->m_style.border);
        paintMark(painter, area);
    }

    [[nodiscard]] core::AutomationInfo automationInfo() const override {
        static constexpr std::array kNames{"saturation and value", "hue", "alpha"};
        const Hsv& hsv = m_owner->m_hsv;
        core::AutomationInfo info{.role = core::AutomationRole::Slider,
                                  .name = kNames.at(static_cast<std::size_t>(m_part)),
                                  .state = {.enabled = isEnabled(), .focused = m_focused},
                                  .actions = {}};
        if (m_part == Part::Hue) {
            info.value = static_cast<double>(hsv.hue);
        } else if (m_part == Part::Alpha) {
            info.value = static_cast<double>(m_owner->m_alpha);
        } else {
            info.value = hexOf(m_owner->color(), false);
        }
        return info;
    }

private:
    /// Where the colour is: from 0 to 1 to the right and down.
    [[nodiscard]] Point share() const {
        const Hsv& hsv = m_owner->m_hsv;
        switch (m_part) {
        case Part::Tone:
            return {.x = hsv.saturation, .y = 1.0F - hsv.value};
        case Part::Hue:
            return {.x = hsv.hue / kTurn, .y = 0.5F};
        case Part::Alpha:
            return {.x = m_owner->m_alpha, .y = 0.5F};
        }
        return {};
    }

    void chooseAt(Point share) const {
        const float x = std::clamp(share.x, 0.0F, 1.0F);
        Choice choice{.hsv = m_owner->m_hsv, .alpha = m_owner->m_alpha};
        switch (m_part) {
        case Part::Tone:
            choice.hsv.saturation = x;
            choice.hsv.value = 1.0F - std::clamp(share.y, 0.0F, 1.0F);
            break;
        case Part::Hue: // The end is red again, a step before it: 360 is 0.
            choice.hsv.hue = std::min(x * kTurn, kTurn - 0.01F);
            break;
        case Part::Alpha:
            choice.alpha = x;
            break;
        }
        m_owner->choose(choice);
    }

    void chooseUnder(Point position) const {
        const Rect area = contentBounds();
        chooseAt({.x = (position.x - area.left()) / std::max(area.size.width, 1.0F),
                  .y = (position.y - area.top()) / std::max(area.size.height, 1.0F)});
    }

    [[nodiscard]] core::Reply move(core::NavigationDirection direction) const {
        constexpr float kStep = 0.01F;
        Point to = share();
        if (direction == core::NavigationDirection::Left) {
            to.x -= kStep;
        } else if (direction == core::NavigationDirection::Right) {
            to.x += kStep;
        } else if (m_part == Part::Tone && direction == core::NavigationDirection::Up) {
            to.y -= kStep;
        } else if (m_part == Part::Tone && direction == core::NavigationDirection::Down) {
            to.y += kStep;
        } else {
            return core::Reply::unhandled();
        }
        const Choice before{.hsv = m_owner->m_hsv, .alpha = m_owner->m_alpha};
        chooseAt(to);
        m_owner->finish(before);
        return core::Reply::handled();
    }

    [[nodiscard]] core::Reply onPointer(const core::Intent& intent) {
        if (const auto* down = std::get_if<core::PointerDown>(&intent);
            down != nullptr && down->button == platform::PointerButton::Primary) {
            m_before = Choice{.hsv = m_owner->m_hsv, .alpha = m_owner->m_alpha};
            m_owner->m_isDragged = true;
            chooseUnder(down->position);
            return core::Reply::handled().capturePointer();
        }
        if (const auto* moved = std::get_if<core::PointerMove>(&intent);
            moved != nullptr && m_before) {
            chooseUnder(moved->position);
            return core::Reply::handled();
        }
        if (const auto* up = std::get_if<core::PointerUp>(&intent);
            up != nullptr && up->button == platform::PointerButton::Primary) {
            if (const std::optional<Choice> before = std::exchange(m_before, std::nullopt)) {
                m_owner->m_isDragged = false;
                m_owner->finish(*before);
            }
            return core::Reply::handled().releasePointer();
        }
        return core::Reply::unhandled();
    }

    void paintTone(render::Painter& painter, Rect area) const {
        const Color hue =
            toColor({.hue = m_owner->m_hsv.hue, .saturation = 1.0F, .value = 1.0F}, 1.0F);
        painter.fillRect(area, across(area, kWhite, hue));
        painter.fillRect(area, render::LinearGradient{
                                   .start = area.origin,
                                   .end = {.x = area.left(), .y = area.bottom()},
                                   .stops = {{.offset = 0.0F, .color = withAlpha(kBlack, 0.0F)},
                                             {.offset = 1.0F, .color = kBlack}}});
    }

    static void paintHue(render::Painter& painter, Rect area) {
        constexpr int kSixths = 6;
        std::vector<render::GradientStop> stops;
        for (int i = 0; i <= kSixths; ++i) {
            const float offset = static_cast<float>(i) / static_cast<float>(kSixths);
            stops.push_back({.offset = offset,
                             .color = toColor({.hue = std::fmod(offset * kTurn, kTurn),
                                               .saturation = 1.0F,
                                               .value = 1.0F})});
        }
        painter.fillRect(area, render::LinearGradient{.start = area.origin,
                                                      .end = {.x = area.right(), .y = area.top()},
                                                      .stops = std::move(stops)});
    }

    /// A light ring in a dark one, which shows on any colour.
    void paintMark(render::Painter& painter, Rect area) const {
        constexpr float kRadius = 6.0F;
        const Point at = share();
        const Point centre{.x = area.left() + (at.x * area.size.width),
                           .y = area.top() + (at.y * area.size.height)};
        const bool isTone = m_part == Part::Tone;
        const Size half = isTone ? Size{.width = kRadius, .height = kRadius}
                                 : Size{.width = 3.0F, .height = area.size.height / 2.0F};
        const Rect outer{.origin = {.x = std::clamp(centre.x, area.left() + half.width,
                                                    area.right() - half.width) -
                                         half.width,
                                    .y = std::clamp(centre.y, area.top() + half.height,
                                                    area.bottom() - half.height) -
                                         half.height},
                         .size = {.width = 2.0F * half.width, .height = 2.0F * half.height}};
        const Rect inner{
            .origin = {.x = outer.left() + 1.0F, .y = outer.top() + 1.0F},
            .size = {.width = outer.size.width - 2.0F, .height = outer.size.height - 2.0F}};
        painter.strokeBorder(outer, CornerRadii::all(isTone ? kRadius : 2.0F), 1.0F, kBlack);
        painter.strokeBorder(inner, CornerRadii::all(isTone ? kRadius - 1.0F : 1.0F), 1.5F, kWhite);
    }

    ColorPicker* m_owner;
    Part m_part;
    std::optional<Choice> m_before; ///< While dragged.
    bool m_focused = false;
};

/// Shows the colour.
class ColorPicker::Swatch final : public core::Widget {
public:
    explicit Swatch(const ColorPicker& owner)
        : Widget(owner.context())
        , m_owner{&owner} {}

protected:
    [[nodiscard]] Size measureContent(const BoxConstraints& constraints) override {
        return constraints.constrain(Size{.width = 40.0F, .height = 24.0F});
    }

    void paint(render::Painter& painter) const override {
        const Rect area = contentBounds();
        paintChecker(painter, area);
        painter.fillRect(area, m_owner->color());
        painter.strokeBorder(area, CornerRadii::all(0.0F), 1.0F, m_owner->m_style.border);
    }

private:
    const ColorPicker* m_owner;
};

Expected<std::unique_ptr<ColorPicker>> ColorPicker::create(core::UiContext& context,
                                                           const render::TextShaper& shaper,
                                                           platform::Clipboard* clipboard,
                                                           const ColorPickerStyle& style,
                                                           render::Color color, bool hasAlpha) {
    auto picker = std::make_unique<ColorPicker>(ConstructionKey{}, context, style, color, hasAlpha);
    auto hex = TextField::create(context, shaper, clipboard, style.field, hexOf(color, hasAlpha));
    std::vector<NumberFieldOptions> parts(3);
    const std::array names{"R", "G", "B"};
    const std::array<Color, 3> strips{Color::fromHex(0xC62828FFU), Color::fromHex(0x2E7D32FFU),
                                      Color::fromHex(0x1565C0FFU)};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        NumberFieldOptions& part = parts.at(i);
        part.range = {.min = 0.0, .max = 255.0, .step = 1.0};
        part.decimals = 0;
        part.dragStep = 1.0;
        part.label = names.at(i);
        part.labelColor = strips.at(i);
    }
    auto rgb = VectorField::create(context, shaper, clipboard, style.field, parts);
    if (!hex || !rgb) {
        return std::unexpected{hex ? rgb.error() : hex.error()};
    }
    if (Expected<void> wide =
            (*hex)->setModifiers(layout::ModifierChain{}.then(layout::weight(1.0F)));
        !wide) {
        return std::unexpected{wide.error()};
    }
    ColorPicker& made = *picker;
    made.m_area = &made.addChild(std::make_unique<Track>(made, Track::Part::Tone));
    made.m_hue = &made.addChild(std::make_unique<Track>(made, Track::Part::Hue));
    if (hasAlpha) {
        made.m_alphaStrip = &made.addChild(std::make_unique<Track>(made, Track::Part::Alpha));
    }
    LinearPanel& row = made.addChild(makeRow(
        context, {.spacing = style.spacing, .crossAxis = layout::CrossAxisAlignment::Center}));
    row.addChild(std::make_unique<Swatch>(made));
    made.m_hex = &row.addChild(std::move(*hex));
    made.m_rgb = &made.addChild(std::move(*rgb));
    made.connectFields();
    made.showInFields();
    return picker;
}

ColorPicker::ColorPicker(ConstructionKey /*key*/, core::UiContext& context,
                         const ColorPickerStyle& style, Color color, bool hasAlpha)
    : LinearPanel(context, layout::Axis::Vertical,
                  {.spacing = style.spacing, .crossAxis = layout::CrossAxisAlignment::Stretch})
    , m_style{style}
    , m_hsv{toHsv(color)}
    , m_alpha{color.a}
    , m_hasAlpha{hasAlpha} {}

Size ColorPicker::measureContent(const BoxConstraints& constraints) {
    const float width =
        std::clamp(m_style.area.width, constraints.minWidth(), constraints.maxWidth());
    return LinearPanel::measureContent(BoxConstraints::create(constraints.minWidth(), width,
                                                              constraints.minHeight(),
                                                              constraints.maxHeight())
                                           .value_or(constraints));
}

void ColorPicker::connectFields() {
    m_hex->setOnChange(
        [this](const std::string& text) { m_hex->setValid(parseHex(text).has_value()); });
    m_hex->setOnCommit([this](const std::string& text) {
        const Choice before{.hsv = m_hsv, .alpha = m_alpha};
        if (std::optional<Color> color = parseHex(text)) {
            if (!m_hasAlpha) {
                color->a = m_alpha;
            }
            take(*color);
        }
        showInFields(); // As it is written here, or what it was if it was no colour.
        finish(before);
    });
    m_rgb->setOnChange([this](const std::vector<double>& parts) {
        const auto part = [&parts](std::size_t i) {
            return static_cast<float>(parts.at(i)) / kByte;
        };
        take({.r = part(0), .g = part(1), .b = part(2), .a = m_alpha});
    });
    m_rgb->setOnCommit([this](const std::vector<double>& /*parts*/) {
        if (m_onCommit) {
            m_onCommit(color());
        }
    });
}

void ColorPicker::take(Color color) {
    Hsv hsv = toHsv(color);
    if (hsv.value == 0.0F) {
        hsv.saturation = m_hsv.saturation;
    }
    if (hsv.saturation == 0.0F || hsv.value == 0.0F) {
        hsv.hue = m_hsv.hue; // A grey has none: going back to a colour finds it again.
    }
    choose({.hsv = hsv, .alpha = color.a});
}

void ColorPicker::choose(Choice choice) {
    if (choice.hsv == m_hsv && choice.alpha == m_alpha) {
        return;
    }
    m_hsv = choice.hsv;
    m_alpha = choice.alpha;
    showInFields();
    invalidate();
    if (m_onChange) {
        m_onChange(color());
    }
}

void ColorPicker::finish(const Choice& before) {
    if ((before.hsv != m_hsv || before.alpha != m_alpha) && m_onCommit) {
        m_onCommit(color());
    }
}

void ColorPicker::showInFields() {
    const Color shown = color();
    if (const std::string hex = hexOf(shown, m_hasAlpha); hex != m_hex->text()) {
        m_hex->setValid(m_hex->setText(hex).has_value());
    } else {
        m_hex->setValid(true);
    }
    const auto byte = [](float part) { return static_cast<double>(std::round(part * kByte)); };
    m_rgb->setValues(std::array{byte(shown.r), byte(shown.g), byte(shown.b)});
}

void ColorPicker::setColor(Color color) {
    if (m_isDragged || nearlyEqual(color, this->color())) {
        return;
    }
    const auto onChange = std::exchange(m_onChange, nullptr);
    take(color);
    m_onChange = onChange;
}

Rect ColorPicker::areaBounds() const {
    return m_area->bounds();
}

Rect ColorPicker::hueBounds() const {
    return m_hue->bounds();
}

std::optional<Rect> ColorPicker::alphaBounds() const {
    return m_alphaStrip != nullptr ? std::optional{m_alphaStrip->bounds()} : std::nullopt;
}

Expected<std::unique_ptr<ColorField>> ColorField::create(core::UiContext& context,
                                                         const render::TextShaper& shaper,
                                                         platform::Clipboard* clipboard,
                                                         const ColorFieldStyle& style,
                                                         render::Color color, bool hasAlpha) {
    auto picker = ColorPicker::create(context, shaper, clipboard, style.picker, color, hasAlpha);
    if (!picker) {
        return std::unexpected{picker.error()};
    }
    auto field = std::make_unique<ColorField>(ConstructionKey{}, context, style, color);
    // The popup may outlive the field, so it looks the field up each time.
    const auto found = [&context, handle = field->handle()] {
        return dynamic_cast<ColorField*>(context.resolve(handle));
    };
    (*picker)->setOnChange([found](Color chosen) {
        if (ColorField* const owner = found(); owner != nullptr) {
            owner->m_color = chosen;
            owner->invalidate();
            if (owner->m_onChange) {
                owner->m_onChange(chosen);
            }
        }
    });
    (*picker)->setOnCommit([found](Color chosen) {
        if (const ColorField* const owner = found(); owner != nullptr && owner->m_onCommit) {
            owner->m_onCommit(chosen);
        }
    });
    field->m_untaken = std::make_unique<Popup>(context, style.popup);
    field->m_popup = field->m_untaken->handle();
    field->m_picker = field->m_untaken->setContent(std::move(*picker)).handle();
    return field;
}

ColorField::ColorField(ConstructionKey /*key*/, core::UiContext& context,
                       const ColorFieldStyle& style, Color color)
    : Pressable(context)
    , m_style{style}
    , m_color{color} {}

std::unique_ptr<Popup> ColorField::takePopup() {
    COIL_EXPECTS(m_untaken != nullptr);
    return std::move(m_untaken);
}

void ColorField::setColor(Color color) {
    if (color == m_color) {
        return;
    }
    m_color = color;
    if (auto* const picker = dynamic_cast<ColorPicker*>(context().resolve(m_picker));
        picker != nullptr) {
        picker->setColor(color);
    }
    invalidate();
}

void ColorField::clicked() {
    if (auto* const popup = dynamic_cast<Popup*>(context().resolve(m_popup)); popup != nullptr) {
        popup->openAt(toRoot(bounds()));
    }
}

Size ColorField::measureContent(const BoxConstraints& constraints) {
    return constraints.constrain(m_style.size);
}

void ColorField::paint(render::Painter& painter) const {
    const Rect area = contentBounds();
    const CornerRadii radii = CornerRadii::all(m_style.cornerRadius);
    if (m_color.a < 1.0F) {
        paintChecker(painter, area);
    }
    painter.fillRoundedRect(area, radii, m_color);
    if (isFocused()) {
        painter.strokeBorder(area, radii, 2.0F, m_style.focusRing);
    } else {
        painter.strokeBorder(area, radii, 1.0F,
                             isHovered() && isEnabled() ? m_style.hoveredBorder : m_style.border);
    }
}

core::AutomationInfo ColorField::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Button,
                                .value = hexOf(m_color, true),
                                .state = {.enabled = isEnabled(), .focused = isFocused()},
                                .actions = {"press"}};
}

} // namespace coil::widgets
