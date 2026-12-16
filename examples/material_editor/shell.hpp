#pragma once

#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace material_editor {

/// A widget that draws nothing and stacks its children: the root, so that menus lie over the rest.
class Stack final : public coil::core::Widget {
public:
    explicit Stack(coil::core::UiContext& context)
        : Widget(context) {}
};

/// Children top to bottom across the whole width, each at its own height; the one added with
/// height 0 gets what is left.
class Rows final : public coil::core::Widget {
public:
    explicit Rows(coil::core::UiContext& context)
        : Widget(context) {}

    template <typename W>
    W& add(std::unique_ptr<W> child, float height) {
        m_heights.push_back(height);
        return addChild(std::move(child));
    }

protected:
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void arrangeContent(coil::foundation::Rect content) override;

private:
    std::vector<float> m_heights;
};

/// One line at the bottom of the window: what just happened on the left, the state of the view on
/// the right. Automation: role Label, name = the left text.
class StatusBar final : public coil::core::Widget {
public:
    static constexpr float kHeight = 26.0F;

    /// Borrows `text`, which must outlive the bar.
    StatusBar(coil::core::UiContext& context, const TextCache& text);

    void setMessage(std::string message);
    void setInfo(std::string info);

    [[nodiscard]] const std::string& message() const noexcept { return m_message; }

protected:
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    const TextCache* m_text;
    std::string m_message;
    std::string m_info;
};

} // namespace material_editor
