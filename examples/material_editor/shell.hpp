#pragma once

#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/render/painter.hpp>

#include <optional>
#include <string>

namespace material_editor {

/// One line at the bottom of the window: what just happened on the left, the state of the view on
/// the right. Automation: role Label, name = the left text.
class StatusBar final : public coil::core::Widget {
public:
    static constexpr float kHeight = 26.0F;

    /// Borrows `text`, which must outlive the bar.
    StatusBar(coil::core::UiContext& context, const TextCache& text);

    void setMessage(std::string message);
    void setInfo(std::string info);
    /// Shows a bar, filled as far as `part` (0 to 1), or none.
    void setProgress(std::optional<double> part);

    [[nodiscard]] const std::string& message() const noexcept { return m_message; }

protected:
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    const TextCache* m_text;
    std::string m_message;
    std::string m_info;
    std::optional<double> m_progress;
};

} // namespace material_editor
