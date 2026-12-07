#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <string_view>
#include <utility>

namespace coil::core {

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

void Widget::insertOwned(std::size_t index, std::unique_ptr<Widget> child) {
    COIL_EXPECTS(m_context->isUiThread());
    COIL_EXPECTS(child->m_context == m_context);
    COIL_EXPECTS(index <= m_children.size());
    child->m_parent = this;
    m_children.insert(std::next(m_children.begin(), static_cast<std::ptrdiff_t>(index)),
                      std::move(child));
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
    render::Painter clip{target};
    clip.pushClip(bounds());
    {
        // Rule 3: a painter of its own, so the widget's open clips close here and its extra pops
        // can't reach the clips around it.
        render::Painter own{target};
        paint(own);
    }
    for (const std::unique_ptr<Widget>& child : m_children) {
        child->paintTree(target);
    }
    clip.popClip();
}

void Widget::paint(render::Painter& /*painter*/) const {}

// Red stubs (SPEC-0039): nothing stored, empty snapshots.
Expected<void> Widget::setAutomationId(std::string_view /*segment*/) {
    return {};
}

AutomationNode Widget::automationSnapshot() const {
    return AutomationNode{};
}

AutomationInfo Widget::automationInfo() const {
    return AutomationInfo{};
}

} // namespace coil::core
