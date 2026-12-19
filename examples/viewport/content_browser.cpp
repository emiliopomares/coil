#include "content_browser.hpp"

#include "content_icons.hpp"
#include "content_model.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/breadcrumbs.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/scroll_view.hpp>
#include <coil/widgets/theme.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace viewport_demo {

namespace {

using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::render::Color;

constexpr Color kPaneFill = Color::fromHex(0x1B1B21FFU);
constexpr Color kGridFill = Color::fromHex(0x15151AFFU);
constexpr Color kRowHover = Color::fromHex(0x2E2E3AFFU);
constexpr Color kCardFill = Color::fromHex(0x24242CFFU);
constexpr Color kCardHover = Color::fromHex(0x6A6A7AFFU);
constexpr Color kGhostFill = Color::fromHex(0x24242CCCU);
constexpr Color kDropHighlight = Color::fromHex(0x4C9AFFFFU);
constexpr Color kText = Color::fromHex(0xE8E8ECFFU);
constexpr Color kDimText = Color::fromHex(0x9A9AA6FFU);
constexpr Color kDarkText = Color::fromHex(0x1A1A1AFFU);
constexpr float kTextSize = 13.0F;
constexpr float kInset = 8.0F;
constexpr float kHeadingInset = 2.0F; ///< Its parts have room around them.
constexpr float kCardRadius = 6.0F;
constexpr float kGhostWidth = 160.0F;
constexpr float kGhostHeight = 40.0F;
constexpr float kGhostIcon = 28.0F;

[[nodiscard]] bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() && point.x < rect.right() &&
           point.y < rect.bottom();
}

[[nodiscard]] Rect makeRect(float x, float y, float width, float height) noexcept {
    return Rect{.origin = {.x = x, .y = y},
                .size = {.width = std::max(width, 0.0F), .height = std::max(height, 0.0F)}};
}

/// Measures `widget` to exactly `rect`'s size and arranges it there.
void place(coil::core::Widget& widget, Rect rect) {
    const Expected<coil::layout::BoxConstraints> tight =
        coil::layout::BoxConstraints::tight(rect.size);
    COIL_EXPECTS(tight.has_value()); // makeRect keeps sizes >= 0; layout keeps them finite
    static_cast<void>(widget.measure(*tight));
    widget.arrange(rect);
}

[[nodiscard]] Color headerColor(ContentKind kind) noexcept {
    return kind == ContentKind::Texture ? kTextureHeader : kFbxHeader;
}

[[nodiscard]] Expected<std::unique_ptr<coil::widgets::Label>>
makeLabel(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
          coil::render::FontId font, Color color, std::string text,
          coil::widgets::TextAlignment alignment = coil::widgets::TextAlignment::Start) {
    Expected<std::unique_ptr<coil::widgets::Label>> label = coil::widgets::Label::create(
        context, shaper, {.font = font, .size = kTextSize, .color = color}, std::move(text));
    if (label) {
        (*label)->setAlignment(alignment);
    }
    return label;
}

/// Whether a primary press or release.
template <typename Event>
[[nodiscard]] const Event* primary(const coil::core::Intent& intent) {
    const auto* event = std::get_if<Event>(&intent);
    return event != nullptr && event->button == coil::platform::PointerButton::Primary ? event
                                                                                       : nullptr;
}

/// One line of the folder pane: highlighted under the pointer, clicked by a primary press and
/// release inside it. Automation: role ListItem, named `name`, offering "press".
class FolderRow final : public coil::core::Widget {
public:
    FolderRow(coil::core::UiContext& context, std::string name, std::function<void()> onClick)
        : Widget(context)
        , m_name{std::move(name)}
        , m_onClick{std::move(onClick)} {}

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override {
        const coil::core::Intent& intent = event.intent();
        if (std::holds_alternative<coil::core::PointerEnter>(intent) ||
            std::holds_alternative<coil::core::PointerLeave>(intent)) {
            m_hovered = std::holds_alternative<coil::core::PointerEnter>(intent);
            invalidate();
            return coil::core::Reply::handled();
        }
        if (primary<coil::core::PointerDown>(intent) != nullptr) {
            m_pressed = true;
            return coil::core::Reply::handled().capturePointer();
        }
        if (const auto* up = primary<coil::core::PointerUp>(intent); up != nullptr && m_pressed) {
            m_pressed = false;
            if (contains(bounds(), up->position)) {
                m_onClick();
            }
            return coil::core::Reply::handled().releasePointer();
        }
        return coil::core::Reply::unhandled();
    }

protected:
    void arrangeContent(Rect contentBounds) override {
        for (std::size_t i = 0; i < childCount(); ++i) {
            place(childAt(i),
                  makeRect(contentBounds.left() + kInset, contentBounds.top(),
                           contentBounds.size.width - kInset, contentBounds.size.height));
        }
    }

    void paint(coil::render::Painter& painter) const override {
        if (m_hovered) {
            painter.fillRect(bounds(), kRowHover);
        }
    }

    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override {
        return {.role = coil::core::AutomationRole::ListItem, .name = m_name, .actions = {"press"}};
    }

private:
    std::string m_name;
    std::function<void()> m_onClick;
    bool m_hovered = false;
    bool m_pressed = false;
};

/// The folders in `location`, outermost first.
[[nodiscard]] std::vector<std::string> partsOf(const std::string& location) {
    std::vector<std::string> parts;
    for (const std::filesystem::path& part : std::filesystem::path{location}) {
        parts.push_back(part.string());
    }
    return parts;
}

/// The heading of the folder pane: the way to the folder, or why another one cannot be opened.
class Heading final : public coil::core::Widget {
public:
    explicit Heading(coil::core::UiContext& context)
        : Widget(context) {}

protected:
    void arrangeContent(Rect contentBounds) override {
        for (std::size_t i = 0; i < childCount(); ++i) {
            place(childAt(i),
                  makeRect(contentBounds.left() + kHeadingInset, contentBounds.top(),
                           contentBounds.size.width - kHeadingInset, contentBounds.size.height));
        }
    }
};

/// One content file: a coloured header naming its kind, the kind's icon and the file name. A
/// primary press and a move of kDragThreshold drags it, shown by the ghost; the release drops it.
/// Automation: role ListItem, named after the file, described by its kind, offering "drag" (onto
/// the 3D view) and "menu" (a context menu).
class ContentCard final : public coil::core::Widget {
public:
    ContentCard(coil::core::UiContext& context, ContentFile file, const ContentIcons& icons,
                DragGhost& ghost, const std::function<void(const ContentFile&, Point)>& onDrop,
                const std::function<void(const CardMenuRequest&)>& onMenu)
        : Widget(context)
        , m_file{std::move(file)}
        , m_icons{&icons}
        , m_ghost{&ghost}
        , m_onDrop{&onDrop}
        , m_onMenu{&onMenu} {}

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override {
        const coil::core::Intent& intent = event.intent();
        if (std::holds_alternative<coil::core::PointerEnter>(intent) ||
            std::holds_alternative<coil::core::PointerLeave>(intent)) {
            m_hovered = std::holds_alternative<coil::core::PointerEnter>(intent);
            invalidate();
            return coil::core::Reply::handled();
        }
        if (const auto* down = primary<coil::core::PointerDown>(intent)) {
            m_pressAt = down->position;
            return coil::core::Reply::handled().capturePointer();
        }
        if (const auto* move = std::get_if<coil::core::PointerMove>(&intent);
            move != nullptr && m_pressAt) {
            const float dx = move->position.x - m_pressAt->x;
            const float dy = move->position.y - m_pressAt->y;
            m_dragging = m_dragging || std::hypot(dx, dy) >= kDragThreshold;
            if (m_dragging) {
                m_ghost->move(m_file, move->position);
            }
            return coil::core::Reply::handled();
        }
        if (const auto* up = primary<coil::core::PointerUp>(intent); up != nullptr && m_pressAt) {
            const bool dropped = m_dragging && m_ghost->overTarget();
            endDrag();
            if (dropped && *m_onDrop) {
                (*m_onDrop)(m_file, up->position);
            }
            return coil::core::Reply::handled().releasePointer();
        }
        if (const auto* request = std::get_if<coil::core::OpenContextMenu>(&intent);
            request != nullptr && *m_onMenu) {
            (*m_onMenu)(CardMenuRequest{
                .file = m_file, .window = request->window, .position = request->position});
            return coil::core::Reply::handled();
        }
        if (std::holds_alternative<coil::core::Cancel>(intent) && m_pressAt) {
            endDrag();
            return coil::core::Reply::handled().releasePointer();
        }
        return coil::core::Reply::unhandled();
    }

    [[nodiscard]] const ContentFile& file() const noexcept { return m_file; }

protected:
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override {
        return {.role = coil::core::AutomationRole::ListItem,
                .name = m_file.path.filename().string(),
                .description = m_file.kind == ContentKind::Texture ? "Texture" : "FBX",
                .state = {.busy = m_dragging},
                .actions = {"drag", "menu"}};
    }

    /// Child 0: the header's kind label; child 1: the file name.
    void arrangeContent(Rect contentBounds) override {
        const float left = contentBounds.left();
        const float width = contentBounds.size.width;
        place(childAt(0), makeRect(left, contentBounds.top(), width, kCardHeader));
        const float nameHeight = kCardHeader;
        place(childAt(1), makeRect(left + (kInset / 2.0F),
                                   contentBounds.bottom() - nameHeight - (kInset / 2.0F),
                                   width - kInset, nameHeight));
    }

    void paint(coil::render::Painter& painter) const override {
        const Rect card = contentBounds();
        const coil::render::CornerRadii radii = coil::render::CornerRadii::all(kCardRadius);
        painter.fillRoundedRect(card, radii, kCardFill);
        painter.fillRoundedRect(
            makeRect(card.left(), card.top(), card.size.width, kCardHeader),
            coil::render::CornerRadii{.topLeft = kCardRadius, .topRight = kCardRadius},
            headerColor(m_file.kind));
        if (const std::optional<coil::render::SurfaceId> icon = m_icons->surface(m_file.kind)) {
            painter.drawSurface(makeRect(card.left() + ((card.size.width - kCardIcon) / 2.0F),
                                         card.top() + kCardHeader + kInset, kCardIcon, kCardIcon),
                                *icon);
        }
        if (m_hovered || m_dragging) {
            painter.strokeBorder(card, radii, 1.0F, kCardHover);
        }
    }

private:
    void endDrag() {
        m_pressAt.reset();
        if (m_dragging) {
            m_dragging = false;
            m_ghost->end();
            invalidate();
        }
    }

    ContentFile m_file;
    const ContentIcons* m_icons;
    DragGhost* m_ghost;
    const std::function<void(const ContentFile&, Point)>* m_onDrop;
    const std::function<void(const CardMenuRequest&)>* m_onMenu; ///< The browser's.
    std::optional<Point> m_pressAt;
    bool m_hovered = false;
    bool m_dragging = false;
};

} // namespace

/// A column of rows under a heading, on the pane colour.
class FolderPane final : public coil::core::Widget {
public:
    explicit FolderPane(coil::core::UiContext& context)
        : Widget(context) {}

protected:
    [[nodiscard]] Size measureContent(const coil::layout::BoxConstraints& constraints) override {
        return constraints.constrain(constraints.loosen().constrain(Size{}));
    }

    void arrangeContent(Rect contentBounds) override {
        float top = contentBounds.top() + (kInset / 2.0F);
        for (std::size_t i = 0; i < childCount(); ++i) {
            place(childAt(i),
                  makeRect(contentBounds.left(), top, contentBounds.size.width, kFolderRow));
            top += kFolderRow;
        }
    }

    void paint(coil::render::Painter& painter) const override {
        painter.fillRect(bounds(), kPaneFill);
    }
};

Expected<std::unique_ptr<DragGhost>>
DragGhost::create(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                  coil::render::FontId font, const ContentIcons& icons,
                  std::function<std::optional<Rect>()> dropTarget, ReportError reportError) {
    Expected<std::unique_ptr<coil::widgets::Label>> name =
        makeLabel(context, shaper, font, kText, "");
    if (!name) {
        return std::unexpected{name.error()};
    }
    return std::make_unique<DragGhost>(context, icons, std::move(dropTarget),
                                       std::move(reportError), std::move(*name));
}

DragGhost::DragGhost(coil::core::UiContext& context, const ContentIcons& icons,
                     std::function<std::optional<Rect>()> dropTarget, ReportError reportError,
                     std::unique_ptr<coil::widgets::Label> name)
    : Widget(context)
    , m_icons{&icons}
    , m_dropTarget{std::move(dropTarget)}
    , m_reportError{std::move(reportError)}
    , m_name{&addChild(std::move(name))} {}

void DragGhost::move(const ContentFile& file, Point position) {
    if (m_file != file) {
        if (Expected<void> named = m_name->setText(file.path.filename().string());
            !named && m_reportError) {
            m_reportError(named.error());
        }
        m_file = file;
    }
    m_position = position;
    invalidate();
}

void DragGhost::end() {
    m_file.reset();
    invalidate();
}

bool DragGhost::overTarget() const {
    if (!m_file || !m_dropTarget) {
        return false;
    }
    const std::optional<Rect> target = m_dropTarget();
    return target && contains(*target, m_position);
}

bool DragGhost::hitTest(Point /*position*/) const {
    return false;
}

Rect DragGhost::ghostRect() const {
    return makeRect(m_position.x + kInset, m_position.y + kInset, kGhostWidth, kGhostHeight);
}

void DragGhost::arrangeContent(Rect /*contentBounds*/) {
    if (!m_file) {
        place(*m_name, Rect{});
        return;
    }
    const Rect ghost = ghostRect();
    place(*m_name, makeRect(ghost.left() + kGhostIcon + (2.0F * kInset), ghost.top(),
                            ghost.size.width - kGhostIcon - (3.0F * kInset), ghost.size.height));
}

void DragGhost::paint(coil::render::Painter& painter) const {
    if (!m_file) {
        return; // the name label is arranged to nothing meanwhile
    }
    if (overTarget()) {
        if (const std::optional<Rect> target = m_dropTarget()) {
            painter.strokeBorder(*target, coil::render::CornerRadii{}, 3.0F, kDropHighlight);
        }
    }
    const Rect ghost = ghostRect();
    const coil::render::CornerRadii radii = coil::render::CornerRadii::all(kCardRadius);
    painter.fillRoundedRect(ghost, radii, kGhostFill);
    painter.fillRoundedRect(
        makeRect(ghost.left(), ghost.top(), 4.0F, ghost.size.height),
        coil::render::CornerRadii{.topLeft = kCardRadius, .bottomLeft = kCardRadius},
        headerColor(m_file->kind));
    if (const std::optional<coil::render::SurfaceId> icon = m_icons->surface(m_file->kind)) {
        painter.drawSurface(makeRect(ghost.left() + kInset + 4.0F,
                                     ghost.top() + ((kGhostHeight - kGhostIcon) / 2.0F), kGhostIcon,
                                     kGhostIcon),
                            *icon);
    }
}

Expected<std::unique_ptr<ContentBrowser>>
ContentBrowser::create(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                       coil::render::FontId font, ContentNavigator navigator,
                       const ContentIcons& icons, DragGhost& ghost, Defer defer,
                       ReportError reportError,
                       std::function<void(const ContentFile&, Point)> onDrop) {
    auto browser = std::make_unique<ContentBrowser>(context, shaper, font, std::move(navigator),
                                                    icons, ghost, std::move(defer),
                                                    std::move(reportError), std::move(onDrop));
    if (Expected<void> shown = browser->show(nullptr); !shown) {
        return std::unexpected{shown.error()};
    }
    return browser;
}

ContentBrowser::ContentBrowser(coil::core::UiContext& context,
                               const coil::render::TextShaper& shaper, coil::render::FontId font,
                               ContentNavigator navigator, const ContentIcons& icons,
                               DragGhost& ghost, Defer defer, ReportError reportError,
                               std::function<void(const ContentFile&, Point)> onDrop)
    : m_context{&context}
    , m_shaper{&shaper}
    , m_font{font}
    , m_navigator{std::move(navigator)}
    , m_icons{&icons}
    , m_ghost{&ghost}
    , m_defer{std::move(defer)}
    , m_reportError{std::move(reportError)}
    , m_onDrop{std::move(onDrop)} {
    auto pane = std::make_unique<FolderPane>(context);
    // Cards in rows as wide as the view allows, on the grid colour, scrolled by the wheel or a bar.
    auto grid = std::make_unique<coil::widgets::Panel>(
        context, coil::widgets::PanelStyle{.background = kGridFill, .border = {}});
    m_cardScroll = &grid->addChild(std::make_unique<coil::widgets::ScrollView>(
        context, coil::widgets::ScrollViewStyle{.bar = {}, .step = kScrollStep}));
    m_cardGrid = &m_cardScroll->setContent(
        std::make_unique<coil::widgets::WrapPanel>(context, kCardGap, kCardGap));
    const bool inset =
        m_cardGrid
            ->setModifiers(coil::layout::ModifierChain{}.then(coil::layout::padding(kCardGap)))
            .has_value();
    COIL_EXPECTS(inset); // A constant the factory accepts.
    m_folderPane = pane.get();
    m_folderPaneOwned = std::move(pane);
    m_cardGridOwned = std::move(grid);
}

std::unique_ptr<coil::core::Widget> ContentBrowser::takeFolderPane() {
    COIL_EXPECTS(m_folderPaneOwned != nullptr);
    return std::move(m_folderPaneOwned);
}

std::unique_ptr<coil::core::Widget> ContentBrowser::takeCardGrid() {
    COIL_EXPECTS(m_cardGridOwned != nullptr);
    return std::move(m_cardGridOwned);
}

void ContentBrowser::enter(std::size_t index) {
    const std::vector<std::filesystem::path>& subfolders = m_navigator.listing().subfolders;
    if (index < subfolders.size()) {
        showOrReport(
            m_navigator.enter(*std::next(subfolders.begin(), static_cast<std::ptrdiff_t>(index))));
    }
}

void ContentBrowser::up() {
    showOrReport(m_navigator.up());
}

void ContentBrowser::climb(std::size_t levels) {
    Expected<void> moved;
    for (std::size_t i = 0; i < levels && moved; ++i) {
        moved = m_navigator.up();
    }
    showOrReport(std::move(moved));
}

void ContentBrowser::showOrReport(Expected<void> moved) {
    const std::string problem =
        moved ? std::string{} : std::format("cannot open: {}", moved.error().message());
    m_cardScroll->scrollTo({});
    if (Expected<void> shown = show(moved ? nullptr : &problem); !shown && m_reportError) {
        m_reportError(shown.error());
    }
    if (moved && m_onFolderChanged) {
        m_onFolderChanged(m_navigator.location());
    }
}

void ContentBrowser::setOnFolderChanged(std::function<void(const std::string&)> onFolderChanged) {
    m_onFolderChanged = std::move(onFolderChanged);
}

void ContentBrowser::setOnCardMenu(std::function<void(const CardMenuRequest&)> onCardMenu) {
    m_onCardMenu = std::move(onCardMenu);
}

Expected<void> ContentBrowser::addHeading(const std::string* problem) {
    auto heading = std::make_unique<Heading>(*m_context);
    if (problem != nullptr) {
        Expected<std::unique_ptr<coil::widgets::Label>> label =
            makeLabel(*m_context, *m_shaper, m_font, kDimText, *problem);
        if (!label) {
            return std::unexpected{label.error()};
        }
        heading->addChild(std::move(*label));
    } else {
        const coil::widgets::Theme theme{.font = m_font, .fontSize = kTextSize};
        const std::vector<std::string> parts = partsOf(m_navigator.location());
        Expected<std::unique_ptr<coil::widgets::Breadcrumbs>> way =
            coil::widgets::Breadcrumbs::create(*m_context, *m_shaper, theme.breadcrumbsStyle(),
                                               parts);
        if (!way) {
            return std::unexpected{way.error()};
        }
        (*way)->setOnSelect([this, last = parts.size() - 1](std::size_t part) {
            m_defer([this, levels = last - part] { climb(levels); });
        });
        heading->addChild(std::move(*way));
    }
    m_folderPane->addChild(std::move(heading));
    return {};
}

Expected<void> ContentBrowser::show(const std::string* problem) {
    while (m_folderPane->childCount() > 0) {
        m_folderPane->removeChild(m_folderPane->childAt(m_folderPane->childCount() - 1));
    }
    while (m_cardGrid->childCount() > 0) {
        m_cardGrid->removeChild(m_cardGrid->childAt(m_cardGrid->childCount() - 1));
    }
    if (Expected<void> added = addHeading(problem); !added) {
        return added;
    }

    const auto addRow = [this](std::string text, std::function<void()> onClick) -> Expected<void> {
        auto row = std::make_unique<FolderRow>(*m_context, text, std::move(onClick));
        Expected<std::unique_ptr<coil::widgets::Label>> label =
            makeLabel(*m_context, *m_shaper, m_font, kDimText, std::move(text));
        if (!label) {
            return std::unexpected{label.error()};
        }
        row->addChild(std::move(*label));
        m_folderPane->addChild(std::move(row));
        return {};
    };
    if (!m_navigator.atRoot()) {
        if (Expected<void> added = addRow("../", [this] { m_defer([this] { up(); }); }); !added) {
            return added;
        }
    }
    const std::vector<std::filesystem::path>& subfolders = m_navigator.listing().subfolders;
    for (std::size_t index = 0; index < subfolders.size(); ++index) {
        const std::filesystem::path& folder =
            *std::next(subfolders.begin(), static_cast<std::ptrdiff_t>(index));
        Expected<void> added = addRow(folder.filename().string() + "/",
                                      [this, index] { m_defer([this, index] { enter(index); }); });
        if (!added) {
            return added;
        }
    }

    for (const ContentFile& file : m_navigator.listing().files) {
        auto card = std::make_unique<ContentCard>(*m_context, file, *m_icons, *m_ghost, m_onDrop,
                                                  m_onCardMenu);
        const bool texture = file.kind == ContentKind::Texture;
        Expected<std::unique_ptr<coil::widgets::Label>> kind =
            makeLabel(*m_context, *m_shaper, m_font, texture ? kText : kDarkText,
                      texture ? "Texture" : "FBX", coil::widgets::TextAlignment::Center);
        if (!kind) {
            return std::unexpected{kind.error()};
        }
        Expected<std::unique_ptr<coil::widgets::Label>> name =
            makeLabel(*m_context, *m_shaper, m_font, kText, file.path.filename().string(),
                      coil::widgets::TextAlignment::Center);
        if (!name) {
            return std::unexpected{name.error()};
        }
        if (Expected<void> sized = card->setModifiers(coil::layout::ModifierChain{}.then(
                coil::layout::size({.width = kCardWidth, .height = kCardHeight})));
            !sized) {
            return sized;
        }
        card->addChild(std::move(*kind));
        card->addChild(std::move(*name));
        m_cardGrid->addChild(std::move(card));
    }
    return {};
}

} // namespace viewport_demo
