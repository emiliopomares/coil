#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::core {

namespace {

/// What `a` and `b` have in common; nullopt if they are apart. A common edge counts.
[[nodiscard]] std::optional<foundation::Rect> overlap(foundation::Rect a,
                                                      foundation::Rect b) noexcept {
    const float left = std::max(a.left(), b.left());
    const float top = std::max(a.top(), b.top());
    const float right = std::min(a.right(), b.right());
    const float bottom = std::min(a.bottom(), b.bottom());
    if (right < left || bottom < top) {
        return std::nullopt;
    }
    return foundation::Rect{.origin = {.x = left, .y = top},
                            .size = {.width = right - left, .height = bottom - top}};
}

/// SPEC-0040 rule 1: half-open, so neighbours sharing an edge never both contain a point. False for
/// non-finite coordinates (every comparison with NaN is false; infinities fall outside).
bool contains(foundation::Rect rect, foundation::Point point) {
    return std::isfinite(point.x) && std::isfinite(point.y) && point.x >= rect.left() &&
           point.x < rect.right() && point.y >= rect.top() && point.y < rect.bottom();
}

} // namespace

Widget::Widget(UiContext& context)
    : m_context{&context}
    , m_handle{context.add(*this, WidgetRegistration{})} {}

Widget::~Widget() {
    // SPEC-0036 rule 6: unregister first, then destroy the children last first, each detached
    // before it dies, so no destructor can reach a half-destroyed ancestor.
    m_context->remove(m_handle, WidgetRegistration{});
    while (!m_children.empty()) {
        std::unique_ptr<Widget> child = std::move(m_children.back());
        m_children.pop_back();
        child->m_parent = nullptr;
        child.reset();
    }
}

WidgetHandle Widget::handle() const noexcept {
    return m_handle;
}

UiContext& Widget::context() const noexcept {
    return *m_context;
}

void Widget::invalidate() {
    COIL_EXPECTS(m_context->isUiThread());
    if (platform::FrameScheduler* scheduler = m_context->frameScheduler(); scheduler != nullptr) {
        scheduler->requestFrame();
    }
}

std::optional<platform::Clock::TimePoint> Widget::frameTime() const {
    const platform::FrameScheduler* const scheduler = m_context->frameScheduler();
    return scheduler != nullptr ? std::optional{scheduler->now()} : std::nullopt;
}

void Widget::requestNextFrame() const {
    if (platform::FrameScheduler* const scheduler = m_context->frameScheduler()) {
        scheduler->requestNextFrame();
    }
}

void Widget::requestFrameAfter(platform::Clock::Duration delay) const {
    if (platform::FrameScheduler* const scheduler = m_context->frameScheduler()) {
        scheduler->requestFrameAfter(delay);
    }
}

void Widget::insertOwned(std::size_t index, std::unique_ptr<Widget> child) {
    COIL_EXPECTS(m_context->isUiThread());
    COIL_EXPECTS(child->m_context == m_context);
    COIL_EXPECTS(index <= m_children.size());
    Widget& added = *child;
    child->m_parent = this;
    m_children.insert(std::next(m_children.begin(), static_cast<std::ptrdiff_t>(index)),
                      std::move(child));
    if (added.m_enabled && !isEnabled()) {
        added.announceEnabled();
    }
    invalidate(); // SPEC-0050 rule 2
}

void Widget::removeChild(Widget& child) {
    std::unique_ptr<Widget> owned = takeChild(child);
    owned.reset();
}

std::unique_ptr<Widget> Widget::takeChild(Widget& child) {
    COIL_EXPECTS(m_context->isUiThread());
    COIL_EXPECTS(child.m_parent == this);
    const auto found =
        std::ranges::find_if(m_children, [&child](const std::unique_ptr<Widget>& owned) {
            return owned.get() == &child;
        });
    COIL_EXPECTS(found != m_children.end());
    std::unique_ptr<Widget> owned = std::move(*found);
    m_children.erase(found);
    owned->m_parent = nullptr;
    if (owned->m_enabled && !isEnabled()) {
        owned->announceEnabled();
    }
    invalidate(); // SPEC-0050 rule 2 (removeChild goes through here)
    return owned;
}

Widget* Widget::parent() const noexcept {
    return m_parent;
}

std::size_t Widget::childCount() const noexcept {
    return m_children.size();
}

Widget& Widget::childAt(std::size_t index) const {
    COIL_EXPECTS(index < m_children.size());
    return **std::next(m_children.begin(), static_cast<std::ptrdiff_t>(index));
}

// SPEC-0037 rule 2: every child gets the same constraints; the stack is as big as its largest
// child (the minimum when there are none).
foundation::Size Widget::measureContent(const layout::BoxConstraints& constraints) {
    foundation::Size largest;
    for (const std::unique_ptr<Widget>& child : m_children) {
        if (child->isCollapsed()) {
            continue;
        }
        const foundation::Size size = child->measure(constraints);
        largest.width = std::max(largest.width, size.width);
        largest.height = std::max(largest.height, size.height);
    }
    return constraints.constrain(largest);
}

// SPEC-0037 rule 3: every child gets the whole content rectangle; its own modifiers place it.
void Widget::arrangeContent(foundation::Rect contentBounds) {
    for (const std::unique_ptr<Widget>& child : m_children) {
        child->arrange(contentBounds);
    }
}

// SPEC-0038 rule 2: clip, own drawing, children in order, end of clip.
void Widget::paintTree(render::DrawList& target) const {
    COIL_EXPECTS(m_context->isUiThread());
    paintWithin(target, bounds());
}

void Widget::paintArea(render::DrawList& target, foundation::Rect area) const {
    COIL_EXPECTS(m_context->isUiThread());
    if (m_visibility != Visibility::Visible || m_opacity <= 0.0F) {
        return;
    }
    const std::size_t first = target.commands().size();
    paintOwn(target, area, area);
    if (m_opacity < 1.0F) {
        target.fade(first, m_opacity);
    }
}

void Widget::requestPopupWindow(std::optional<PopupRequest> request) {
    COIL_EXPECTS(m_context->isUiThread());
    if (request == m_popupRequest) {
        return;
    }
    m_popupRequest = request;
    m_context->setPopupRequested(m_handle, request.has_value(), WidgetRegistration{});
    invalidate();
}

void Widget::paintWithin(render::DrawList& target, foundation::Rect visible) const {
    if (m_visibility != Visibility::Visible || m_opacity <= 0.0F) {
        return;
    }
    const std::size_t first = target.commands().size();
    paintOwn(target, visible, bounds());
    if (m_opacity < 1.0F) {
        target.fade(first, m_opacity);
    }
    if (m_renderScale != 1.0F) {
        target.scale(first, m_renderScale, bounds().origin);
    }
}

void Widget::paintOwn(render::DrawList& target, foundation::Rect visible,
                      foundation::Rect clipTo) const {
    render::Painter clip{target};
    clip.pushClip(clipTo);
    {
        // Rule 3: a painter of its own, so the widget's open clips close here and its extra pops
        // can't reach the clips around it.
        render::Painter own{target};
        paint(own);
    }
    for (const std::unique_ptr<Widget>& child : m_children) {
        if (child->m_inPopupWindow) {
            continue; // Its popup window shows it.
        }
        // Rule 7: what lies outside is clipped away, with everything in it. In a long list that is
        // scrolled, that is nearly everything.
        if (const std::optional<foundation::Rect> shown = overlap(visible, child->shownBounds())) {
            const foundation::Point from = child->unscaled(shown->origin);
            child->paintWithin(target,
                               {.origin = from,
                                .size = {.width = shown->size.width / child->m_renderScale,
                                         .height = shown->size.height / child->m_renderScale}});
        }
    }
    clip.popClip();
}

void Widget::paint(render::Painter& /*painter*/) const {}

void Widget::setFocusable(bool focusable) {
    COIL_EXPECTS(m_context->isUiThread());
    m_focusable = focusable;
}

bool Widget::isFocusable() const noexcept {
    return m_focusable && isEnabled() && isVisible();
}

void Widget::setEnabled(bool enabled) {
    COIL_EXPECTS(m_context->isUiThread());
    if (enabled == m_enabled) {
        return;
    }
    m_enabled = enabled;
    if (m_parent == nullptr || m_parent->isEnabled()) {
        announceEnabled();
    }
    invalidate();
}

bool Widget::isEnabled() const noexcept {
    for (const Widget* widget = this; widget != nullptr; widget = widget->m_parent) {
        if (!widget->m_enabled) {
            return false;
        }
    }
    return true;
}

void Widget::enabledChanged() {}

void Widget::announceEnabled() {
    enabledChanged();
    for (const std::unique_ptr<Widget>& child : m_children) {
        if (child->m_enabled) {
            child->announceEnabled();
        }
    }
}

void Widget::setVisibility(Visibility visibility) {
    COIL_EXPECTS(m_context->isUiThread());
    if (visibility == m_visibility) {
        return;
    }
    m_visibility = visibility;
    setCollapsed(visibility == Visibility::Collapsed);
    invalidate();
}

void Widget::setOpacity(float opacity) {
    COIL_EXPECTS(m_context->isUiThread());
    COIL_EXPECTS(opacity >= 0.0F && opacity <= 1.0F);
    if (opacity != m_opacity) {
        m_opacity = opacity;
        invalidate();
    }
}

void Widget::setRenderScale(float scale) {
    COIL_EXPECTS(m_context->isUiThread());
    COIL_EXPECTS(std::isfinite(scale) && scale > 0.0F);
    if (scale != m_renderScale) {
        m_renderScale = scale;
        invalidate();
    }
}

Widget::Placement Widget::placement() const {
    Placement all;
    for (const Widget* widget = this; widget != nullptr; widget = widget->m_parent) {
        const float scale = widget->m_renderScale;
        if (scale != 1.0F) {
            const foundation::Point fixed = widget->bounds().origin;
            all.scale *= scale;
            all.offset = {.x = (all.offset.x * scale) + (fixed.x * (1.0F - scale)),
                          .y = (all.offset.y * scale) + (fixed.y * (1.0F - scale))};
        }
    }
    return all;
}

foundation::Point Widget::toRoot(foundation::Point point) const {
    const Placement at = placement();
    return {.x = (point.x * at.scale) + at.offset.x, .y = (point.y * at.scale) + at.offset.y};
}

foundation::Rect Widget::toRoot(foundation::Rect rect) const {
    const float scale = placement().scale;
    return {.origin = toRoot(rect.origin),
            .size = {.width = rect.size.width * scale, .height = rect.size.height * scale}};
}

foundation::Point Widget::fromRoot(foundation::Point point) const {
    const Placement at = placement();
    return {.x = (point.x - at.offset.x) / at.scale, .y = (point.y - at.offset.y) / at.scale};
}

foundation::Rect Widget::fromRoot(foundation::Rect rect) const {
    const float scale = placement().scale;
    return {.origin = fromRoot(rect.origin),
            .size = {.width = rect.size.width / scale, .height = rect.size.height / scale}};
}

foundation::Point Widget::unscaled(foundation::Point point) const {
    if (m_renderScale == 1.0F) {
        return point;
    }
    const foundation::Point fixed = bounds().origin;
    return {.x = fixed.x + ((point.x - fixed.x) / m_renderScale),
            .y = fixed.y + ((point.y - fixed.y) / m_renderScale)};
}

foundation::Rect Widget::shownBounds() const {
    const foundation::Rect own = bounds();
    return {.origin = own.origin,
            .size = {.width = own.size.width * m_renderScale,
                     .height = own.size.height * m_renderScale}};
}

bool Widget::isVisible() const noexcept {
    for (const Widget* widget = this; widget != nullptr; widget = widget->m_parent) {
        if (widget->m_visibility != Visibility::Visible) {
            return false;
        }
    }
    return true;
}

Expected<void> Widget::setAutomationId(std::string_view segment) {
    if (segment.empty() || segment.find_first_of("/#") != std::string_view::npos) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "an automation id segment must be non-empty, without '/' or '#'");
    }
    m_automationSegment = std::string{segment};
    return {};
}

AutomationNode Widget::automationSnapshot() const {
    COIL_EXPECTS(m_context->isUiThread());
    return snapshotAs({}, 0, 0);
}

AutomationInfo Widget::automationInfo() const {
    return AutomationInfo{};
}

std::vector<AutomationPart> Widget::automationParts() const {
    return {};
}

AutomationNode Widget::partNode(AutomationPart part, std::string_view parentId,
                                const AutomationState& owner) const {
    AutomationInfo info = std::move(part.info);
    info.state.enabled = info.state.enabled && owner.enabled;
    info.state.hidden = info.state.hidden || owner.hidden;
    if (!info.state.enabled) {
        info.actions.clear();
    }
    if (info.state.sensitive) {
        info.value = std::monostate{}; // Rule 7.
    }
    const AutomationState state = info.state;
    AutomationNode node{.id = AutomationId{std::format("{}/{}", parentId, part.segment)},
                        .info = std::move(info),
                        .bounds = toRoot(part.bounds),
                        .widget = m_handle,
                        .part = true,
                        .children = {}};
    node.children.reserve(part.children.size());
    for (AutomationPart& child : part.children) {
        node.children.push_back(partNode(std::move(child), node.id.value(), state));
    }
    return node;
}

AutomationNode Widget::snapshotAs(std::string_view parentId, std::size_t index,
                                  std::size_t repeats) const {
    AutomationInfo info = automationInfo();
    info.state.enabled = info.state.enabled && isEnabled();
    info.state.hidden = info.state.hidden || !isVisible();
    if (!info.state.enabled) {
        info.actions.clear();
    }
    if (info.state.sensitive) {
        info.value = std::monostate{}; // Rule 7.
    }
    // Rules 3-4: the explicit segment (suffixed #n if an earlier sibling has it), or
    // <role>#<index>.
    std::string segment;
    if (m_automationSegment.has_value()) {
        segment = repeats == 0 ? *m_automationSegment
                               : std::format("{}#{}", *m_automationSegment, repeats);
    } else {
        segment = std::format("{}#{}", toString(info.role), index);
    }
    std::string id =
        parentId.empty() ? std::move(segment) : std::format("{}/{}", parentId, segment);

    AutomationNode node{.id = AutomationId{std::move(id)},
                        .info = std::move(info),
                        .bounds = toRoot(bounds()),
                        .widget = m_handle,
                        .part = false,
                        .children = {}};
    node.children.reserve(m_children.size());
    std::map<std::string, std::size_t, std::less<>> seen;
    for (std::size_t childIndex = 0; childIndex < m_children.size(); ++childIndex) {
        const Widget& child =
            **std::next(m_children.begin(), static_cast<std::ptrdiff_t>(childIndex));
        const std::size_t childRepeats =
            child.m_automationSegment.has_value() ? seen[*child.m_automationSegment]++ : 0;
        node.children.push_back(child.snapshotAs(node.id.value(), childIndex, childRepeats));
    }
    for (AutomationPart& part : automationParts()) {
        node.children.push_back(partNode(std::move(part), node.id.value(), node.info.state));
    }
    return node;
}

Widget* Widget::findWidgetAt(foundation::Point position) {
    COIL_EXPECTS(m_context->isUiThread());
    return findWidgetAtUnchecked(position);
}

Widget* Widget::findWidgetAtWithin(foundation::Point position, foundation::Rect area) {
    COIL_EXPECTS(m_context->isUiThread());
    return findWidgetAtIn(position, area);
}

Widget* Widget::findWidgetAtUnchecked(foundation::Point around) {
    return findWidgetAtIn(around, bounds());
}

Widget* Widget::findWidgetAtIn(foundation::Point around, foundation::Rect within) {
    const foundation::Point position = unscaled(around);
    // Rule 2: nothing outside this widget's bounds can be hit, its subtree included.
    if (m_visibility != Visibility::Visible || !contains(within, position)) {
        return nullptr;
    }
    // Rule 3a: the widget may claim the point ahead of its children.
    if (hitTestBeforeChildren(position)) {
        return this;
    }
    // Rule 3: topmost first, the reverse of paint order.
    for (const std::unique_ptr<Widget>& child : std::views::reverse(m_children)) {
        if (Widget* const hit = child->findWidgetAtUnchecked(position); hit != nullptr) {
            return hit;
        }
    }
    // Rule 4.
    return hitTest(position) ? this : nullptr;
}

bool Widget::hitTest(foundation::Point position) const {
    return contains(contentBounds(), position);
}

bool Widget::hitTestBeforeChildren(foundation::Point /*position*/) const {
    return false;
}

Reply Widget::onIntent(const RoutedIntent& /*event*/) {
    return Reply::unhandled();
}

std::optional<foundation::Rect> Widget::textInputArea() const {
    return std::nullopt;
}

bool Widget::takesText() const {
    return false;
}

std::optional<DragPayload> Widget::startDrag(foundation::Point /*position*/) {
    return std::nullopt;
}

void Widget::dragEnded(bool /*dropped*/) {}

bool Widget::dragOver(const DragEvent& /*event*/) {
    return false;
}

void Widget::dragLeft() {}

void Widget::takeDrop(const DragEvent& /*event*/) {}

std::string Widget::tooltip(foundation::Point /*position*/) const {
    return m_tooltip;
}

std::optional<platform::CursorShape> Widget::cursor(foundation::Point /*position*/) const {
    return std::nullopt;
}

} // namespace coil::core
