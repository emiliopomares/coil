#pragma once

#include "editor.hpp"
#include "file_commands.hpp"

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/actions.hpp>
#include <coil/widgets/alert_dialog.hpp>
#include <coil/widgets/toolbar.hpp>
#include <coil/widgets/widget_inspector.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace material_editor {

/// The actions that are not a Command of the Editor.
enum class ShellAction : std::uint8_t {
    New,
    Open,
    Save,
    SaveAs,
    Export,
    CancelExport,
    Close,
    AddNode,
    Inspector
};

[[nodiscard]] constexpr coil::platform::MenuCommand idOf(Command command) noexcept {
    return {.value = 1U + static_cast<std::uint32_t>(command)};
}

[[nodiscard]] constexpr coil::platform::MenuCommand idOf(ShellAction action) noexcept {
    return {.value = 1001U + static_cast<std::uint32_t>(action)};
}

/// Everything the user can do, as actions with their labels and shortcuts. They are disabled while
/// `isBlocked`. `addNode` opens the menu of nodes. The set borrows the rest.
void addActions(coil::widgets::ActionSet& actions, Editor& editor, FileCommands& files,
                coil::widgets::WidgetInspector& inspector, std::function<bool()> isBlocked,
                std::function<void()> addNode);

/// File, Edit and Window.
[[nodiscard]] std::vector<coil::widgets::ActionMenu> appMenus();

/// Adds the buttons of the most used actions to `bar`.
void fillToolbar(coil::widgets::Toolbar& bar);

/// The tool bar's icons: PNG files, kept as surfaces of the pixel size they are shown at.
class ToolbarIcons {
public:
    /// Reads the icons in `folder`; those that cannot be read stay empty, and `editor` says so.
    /// Borrows the bar and the renderer, which must outlive it: call release() before they go.
    ToolbarIcons(coil::widgets::Toolbar& bar, coil::render::RenderBackend& renderer, Editor& editor,
                 std::string_view folder);

    /// Makes the surfaces for a display of `scale` pixels per DIP, if it is another one. Call
    /// before each frame is painted.
    [[nodiscard]] coil::foundation::Expected<void> update(float scale);

    /// Destroys the surfaces; call once frames have stopped.
    [[nodiscard]] coil::foundation::Expected<void> release();

private:
    struct Icon {
        coil::platform::MenuCommand action;
        coil::Image picture;
        coil::render::SurfaceId surface;
    };

    coil::widgets::Toolbar* m_bar;
    coil::render::RenderBackend* m_renderer;
    std::vector<Icon> m_icons;
    std::uint32_t m_side = 0; ///< Of the surfaces, in pixels; 0: there are none.
};

/// Asks whether to save changes, in a dialog over the whole window.
class UnsavedPrompt {
public:
    /// Borrows everything, which must outlive it. The dialog becomes a child of `root`.
    UnsavedPrompt(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                  coil::widgets::AlertDialogStyle style, coil::core::Widget& root);

    /// Asks about `name` from the next update() on. `answer` is called by a later update().
    void ask(const std::string& name, std::function<void(UnsavedChoice)> answer);

    /// Shows or removes the dialog, outside the tree's event handling. `after` gets the focus when
    /// it goes. Call after each batch of input.
    [[nodiscard]] coil::foundation::Expected<void> update(coil::core::IntentRouter& router,
                                                          coil::core::WidgetHandle after);

    [[nodiscard]] bool isOpen() const noexcept { return m_dialog != nullptr || !m_name.empty(); }

private:
    coil::core::UiContext* m_context;
    const coil::render::TextShaper* m_shaper;
    coil::widgets::AlertDialogStyle m_style;
    coil::core::Widget* m_root;
    std::string m_name; ///< To ask about; empty if nothing is waiting.
    std::function<void(UnsavedChoice)> m_answer;
    coil::widgets::AlertDialog* m_dialog = nullptr; ///< Owned by m_root.
    bool m_dismissed = false;
};

} // namespace material_editor
