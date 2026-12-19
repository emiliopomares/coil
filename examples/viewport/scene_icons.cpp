#include "scene_icons.hpp"

#include "orbit_camera.hpp"
#include "scene_outline.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/widgets/tree_view.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <numbers>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

namespace viewport_demo {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;
using coil::widgets::TreeItemId;

constexpr Color kDisc = Color::fromHex(0x1A1A20D9U); // 85 % opaque
constexpr Color kHoverDisc = Color::fromHex(0x2E2E3AE6U);
constexpr Color kAccent = Color::fromHex(0x4C9AFFFFU);
constexpr Color kStem = Color::fromHex(0x9A9AA680U);
constexpr Color kNeutral = Color::fromHex(0x9A9AA6FFU);
constexpr Color kMarqueeFill = Color::fromHex(0x4C9AFF26U); // 15 % opaque
constexpr float kRingWidth = 1.5F;
constexpr float kSelectedRingWidth = 2.5F;
constexpr float kLineWidth = 1.5F;

[[nodiscard]] Point at(Point centre, float dx, float dy) noexcept {
    return Point{.x = centre.x + dx, .y = centre.y + dy};
}

[[nodiscard]] float distanceBetween(Vec3 a, Vec3 b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt((dx * dx) + (dy * dy) + (dz * dz));
}

[[nodiscard]] bool inside(Rect area, Point point) noexcept {
    return point.x >= area.left() && point.x <= area.right() && point.y >= area.top() &&
           point.y <= area.bottom();
}

[[nodiscard]] bool within(Point a, Point b, float radius) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return (dx * dx) + (dy * dy) <= radius * radius;
}

void sun(coil::render::Path& path, Point c) {
    path.addCircle(c, 3.0F);
    for (int ray = 0; ray < 8; ++ray) {
        const float angle = static_cast<float>(ray) * std::numbers::pi_v<float> / 4.0F;
        path.moveTo(at(c, 5.0F * std::cos(angle), 5.0F * std::sin(angle)))
            .lineTo(at(c, 7.5F * std::cos(angle), 7.5F * std::sin(angle)));
    }
}

void camera(coil::render::Path& path, Point c) {
    path.addRect(Rect{.origin = at(c, -7.0F, -4.0F), .size = {.width = 9.0F, .height = 8.0F}});
    path.moveTo(at(c, 2.0F, -1.5F))
        .lineTo(at(c, 7.0F, -4.0F))
        .lineTo(at(c, 7.0F, 4.0F))
        .lineTo(at(c, 2.0F, 1.5F));
}

void cube(coil::render::Path& path, Point c) {
    const std::array<Point, 6> hexagon{at(c, 0.0F, -7.0F), at(c, 6.0F, -3.5F), at(c, 6.0F, 3.5F),
                                       at(c, 0.0F, 7.0F),  at(c, -6.0F, 3.5F), at(c, -6.0F, -3.5F)};
    path.addPolygon(hexagon, true);
    path.moveTo(at(c, -6.0F, -3.5F)).lineTo(c).lineTo(at(c, 6.0F, -3.5F));
    path.moveTo(c).lineTo(at(c, 0.0F, 7.0F));
}

void speaker(coil::render::Path& path, Point c) {
    const std::array<Point, 6> body{at(c, -6.0F, -2.5F), at(c, -3.0F, -2.5F), at(c, 1.0F, -6.0F),
                                    at(c, 1.0F, 6.0F),   at(c, -3.0F, 2.5F),  at(c, -6.0F, 2.5F)};
    path.addPolygon(body, true);
    path.moveTo(at(c, 3.5F, -3.5F)).quadTo(at(c, 6.5F, 0.0F), at(c, 3.5F, 3.5F));
}

void grid(coil::render::Path& path, Point c) {
    for (const float offset : {-6.0F, 0.0F, 6.0F}) {
        path.moveTo(at(c, offset, -6.0F)).lineTo(at(c, offset, 6.0F));
        path.moveTo(at(c, -6.0F, offset)).lineTo(at(c, 6.0F, offset));
    }
}

} // namespace

coil::render::Path iconShape(SceneKind kind, Point centre) {
    coil::render::Path path;
    switch (kind) {
    case SceneKind::Light:
        sun(path, centre);
        break;
    case SceneKind::Camera:
        camera(path, centre);
        break;
    case SceneKind::Mesh:
        cube(path, centre);
        break;
    case SceneKind::Audio:
        speaker(path, centre);
        break;
    case SceneKind::Grid:
        grid(path, centre);
        break;
    case SceneKind::Group:
        break;
    }
    return path;
}

SceneIcons::SceneIcons(coil::core::UiContext& context, const std::vector<SceneObject>& scene,
                       std::function<OrbitCamera()> camera)
    : Widget(context)
    , m_scene(&scene)
    , m_camera(std::move(camera)) {}

void SceneIcons::setSelection(std::vector<TreeItemId> ids) {
    std::ranges::sort(ids);
    const auto repeats = std::ranges::unique(ids);
    ids.erase(repeats.begin(), repeats.end());
    if (ids != m_selection) {
        m_selection = std::move(ids);
        invalidate();
    }
}

bool SceneIcons::isSelected(TreeItemId id) const {
    return std::ranges::binary_search(m_selection, id);
}

void SceneIcons::setMarquee(std::optional<Rect> marquee) {
    if (marquee != m_marquee) {
        m_marquee = marquee;
        invalidate();
    }
}

std::vector<TreeItemId> SceneIcons::iconsIn(Rect area) const {
    std::vector<TreeItemId> ids;
    const std::vector<Shown> icons = shown();
    for (const Shown& icon : std::views::reverse(icons)) { // nearest first
        if (inside(area, icon.centre)) {
            ids.push_back(icon.object->id);
        }
    }
    return ids;
}

void SceneIcons::setShown(bool shown) {
    if (shown != m_shown) {
        m_shown = shown;
        m_hovered.reset();
        invalidate();
    }
}

void SceneIcons::setOnSelect(std::function<void(TreeItemId, bool)> onSelect) {
    m_onSelect = std::move(onSelect);
}

std::vector<SceneIcons::Shown> SceneIcons::shown() const {
    std::vector<Shown> icons;
    if (!m_shown) {
        return icons;
    }
    const OrbitCamera view = m_camera();
    const Rect area = contentBounds();
    const Vec3 eye = view.eye();
    const auto toRoot = [&area](Point local) {
        return Point{.x = area.left() + local.x, .y = area.top() + local.y};
    };
    for (const SceneObject* object : placedObjects(*m_scene)) {
        const Vec3 position = object->position.value_or(Vec3{});
        const std::optional<Point> centre = view.project(position, area.size);
        if (!centre) {
            continue;
        }
        std::optional<Point> ground;
        if (position.y > 0.0F) {
            ground = view.project(Vec3{.x = position.x, .y = 0.0F, .z = position.z}, area.size)
                         .transform(toRoot);
        }
        icons.push_back(Shown{.object = object,
                              .centre = toRoot(*centre),
                              .ground = ground,
                              .distance = distanceBetween(eye, position)});
    }
    std::ranges::stable_sort(icons, std::ranges::greater{}, &Shown::distance);
    return icons;
}

std::optional<Point> SceneIcons::iconCentre(TreeItemId id) const {
    for (const Shown& icon : shown()) {
        if (icon.object->id == id) {
            return icon.centre;
        }
    }
    return std::nullopt;
}

std::optional<TreeItemId> SceneIcons::iconAt(Point position) const {
    const std::vector<Shown> icons = shown();
    for (const Shown& icon : std::views::reverse(icons)) { // nearest first
        if (within(icon.centre, position, kSceneIconRadius)) {
            return icon.object->id;
        }
    }
    return std::nullopt;
}

bool SceneIcons::hitTest(Point position) const {
    return iconAt(position).has_value();
}

void SceneIcons::setHovered(std::optional<TreeItemId> id) {
    if (id != m_hovered) {
        m_hovered = id;
        invalidate();
    }
}

coil::core::Reply SceneIcons::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        const std::optional<TreeItemId> id = iconAt(down->position);
        if (!id || down->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        const coil::platform::KeyModifiers command = coil::platform::commandModifier();
        const bool toggles = (command.super && down->modifiers.super) ||
                             (command.control && down->modifiers.control);
        std::vector<TreeItemId> chosen{*id};
        if (toggles) {
            chosen = m_selection;
            if (isSelected(*id)) {
                std::erase(chosen, *id);
            } else {
                chosen.push_back(*id);
            }
        }
        setSelection(std::move(chosen));
        if (m_onSelect) {
            m_onSelect(*id, toggles);
        }
        return coil::core::Reply::handled();
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        setHovered(iconAt(move->position));
        return coil::core::Reply::unhandled();
    }
    if (std::holds_alternative<coil::core::PointerLeave>(intent)) {
        setHovered(std::nullopt);
    }
    return coil::core::Reply::unhandled();
}

std::optional<coil::platform::CursorShape> SceneIcons::cursor(Point position) const {
    return iconAt(position) ? std::optional{coil::platform::CursorShape::PointingHand}
                            : std::nullopt;
}

void SceneIcons::paint(coil::render::Painter& painter) const {
    const std::vector<Shown> icons = shown();
    if (icons.empty() && !m_marquee) {
        return;
    }
    painter.pushClip(contentBounds());
    const coil::render::StrokeStyle stem{.width = 1.0F, .dashes = {3.0F, 3.0F}};
    const coil::render::StrokeStyle line{.width = kLineWidth,
                                         .cap = coil::render::LineCap::Round,
                                         .join = coil::render::LineJoin::Round};
    for (const Shown& icon : icons) {
        const SceneObject& object = *icon.object;
        const Color colour = object.color.value_or(colorOf(object.kind).value_or(kNeutral));
        const bool selected = isSelected(object.id);
        if (icon.ground) {
            coil::render::Path down;
            down.moveTo(at(icon.centre, 0.0F, kSceneIconRadius)).lineTo(*icon.ground);
            painter.strokePath(down, stem, selected ? kAccent : kStem);
            coil::render::Path foot;
            foot.addCircle(*icon.ground, 2.0F);
            painter.fillPath(foot, selected ? kAccent : kStem);
        }
        coil::render::Path disc;
        disc.addCircle(icon.centre, kSceneIconRadius);
        painter.fillPath(disc, m_hovered == object.id ? kHoverDisc : kDisc);
        painter.strokePath(
            disc, coil::render::StrokeStyle{.width = selected ? kSelectedRingWidth : kRingWidth},
            selected ? kAccent : colour);
        painter.strokePath(iconShape(object.kind, icon.centre), line, colour);
    }
    if (m_marquee) {
        painter.fillRect(*m_marquee, kMarqueeFill);
        painter.strokeBorder(*m_marquee, coil::render::CornerRadii{}, 1.0F, kAccent);
    }
    painter.popClip();
}

coil::core::AutomationInfo SceneIcons::automationInfo() const {
    return coil::core::AutomationInfo{.role = coil::core::AutomationRole::Group,
                                      .name = "Scene icons",
                                      .state = coil::core::AutomationState{.hidden = !m_shown},
                                      .actions = {}};
}

std::vector<coil::core::AutomationPart> SceneIcons::automationParts() const {
    std::vector<coil::core::AutomationPart> parts;
    if (!m_shown) {
        return parts;
    }
    const std::vector<Shown> icons = shown();
    parts.reserve(icons.size());
    // Nearest first: an icon covers those behind it.
    for (const Shown& icon : std::views::reverse(icons)) {
        const coil::foundation::Rect disc{
            .origin = {.x = icon.centre.x - kSceneIconRadius,
                       .y = icon.centre.y - kSceneIconRadius},
            .size = {.width = 2.0F * kSceneIconRadius, .height = 2.0F * kSceneIconRadius}};
        parts.push_back(
            coil::core::AutomationPart{.segment = std::format("icon#{}", icon.object->id.value),
                                       .info = {.role = coil::core::AutomationRole::Button,
                                                .name = icon.object->name,
                                                .state = {.selected = isSelected(icon.object->id)},
                                                .actions = {"press"}},
                                       .bounds = fromRoot(disc),
                                       .children = {}});
    }
    return parts;
}

} // namespace viewport_demo
