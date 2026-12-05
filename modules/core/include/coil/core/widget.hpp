#pragma once

#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>

#include <concepts>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace coil::core {

class UiContext;

/// Base class of every widget, built-in or custom (ADR-0005 Amendment 1, SPEC-0035). Construction
/// registers the widget in its context; destruction unregisters it and destroys its children
/// (SPEC-0036). Neither copyable nor movable.
class Widget {
public:
    virtual ~Widget();
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;
    Widget(Widget&&) = delete;
    Widget& operator=(Widget&&) = delete;

    /// This widget's handle, issued at construction. Never null.
    [[nodiscard]] WidgetHandle handle() const noexcept;
    /// The context this widget is registered in.
    [[nodiscard]] UiContext& context() const noexcept;

    /// Appends `child` as the last child and takes ownership of it. Returns the child.
    /// Preconditions: on the UI thread; `child` is not null and belongs to this widget's context.
    template <std::derived_from<Widget> W>
    W& addChild(std::unique_ptr<W> child) {
        return insertChild(childCount(), std::move(child));
    }

    /// Inserts `child` before the child at `index` (`index == childCount()` appends) and takes
    /// ownership of it. Returns the child.
    /// Preconditions: as addChild; `index <= childCount()`.
    template <std::derived_from<Widget> W>
    W& insertChild(std::size_t index, std::unique_ptr<W> child) {
        COIL_EXPECTS(child != nullptr);
        W* const raw = child.get();
        insertOwned(index, std::move(child));
        return *raw;
    }

    /// Destroys `child` and its whole subtree: the widget's own destructor first, then its children
    /// last first, each detached before it is destroyed. Their handles go stale.
    /// Preconditions: on the UI thread; `child.parent() == this`.
    void removeChild(Widget& child);

    /// Detaches `child` (with its subtree) and gives up ownership of it. Nothing is destroyed;
    /// every handle in the subtree still resolves. The child has no parent until it is added again.
    /// Preconditions: as removeChild.
    [[nodiscard]] std::unique_ptr<Widget> takeChild(Widget& child);

    /// The parent, or nullptr for a top-level widget.
    [[nodiscard]] Widget* parent() const noexcept;
    /// The number of children.
    [[nodiscard]] std::size_t childCount() const noexcept;
    /// The child at `index`, in order. Precondition: `index < childCount()`.
    [[nodiscard]] Widget& childAt(std::size_t index) const;

protected:
    /// Registers this widget in `context`. Precondition: called on `context`'s UI thread.
    explicit Widget(UiContext& context);

private:
    /// Non-template part of insertChild. Precondition: `child` is not null.
    void insertOwned(std::size_t index, std::unique_ptr<Widget> child);

    UiContext* m_context;
    WidgetHandle m_handle;
    Widget* m_parent = nullptr;
    std::vector<std::unique_ptr<Widget>> m_children;
};

} // namespace coil::core
