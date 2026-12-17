#include "app_shell.hpp"

#include "editor.hpp"
#include "file_commands.hpp"
#include "image_resize.hpp"

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/actions.hpp>
#include <coil/widgets/alert_dialog.hpp>
#include <coil/widgets/toolbar.hpp>
#include <coil/widgets/widget_inspector.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace material_editor {

namespace {

using coil::foundation::Expected;
using coil::platform::Key;
using coil::platform::MenuCommand;
using coil::platform::Shortcut;

/// The side of the tool bar's icons, in DIPs.
constexpr float kIconSide = coil::widgets::ToolButtonStyle{}.iconSize;

/// The buttons of the unsaved-changes dialog, in the order of UnsavedChoice.
constexpr std::array kUnsavedButtons{"Don't save", "Cancel", "Save"};

struct IconFile {
    MenuCommand action;
    std::string_view name;
};

/// The tool bar, left to right.
constexpr std::array kToolGroups{
    std::array{IconFile{.action = idOf(ShellAction::New), .name = "new"},
               IconFile{.action = idOf(ShellAction::Open), .name = "open"},
               IconFile{.action = idOf(ShellAction::Save), .name = "save"}},
    std::array{IconFile{.action = idOf(Command::Undo), .name = "undo"},
               IconFile{.action = idOf(Command::Redo), .name = "redo"},
               IconFile{.action = idOf(ShellAction::AddNode), .name = "add"}},
    std::array{IconFile{.action = idOf(Command::Duplicate), .name = "duplicate"},
               IconFile{.action = idOf(Command::Delete), .name = "delete"},
               IconFile{.action = idOf(Command::FrameAll), .name = "frame"}},
};
constexpr IconFile kPreviewsTool{.action = idOf(Command::Previews), .name = "previews"};

/// `key` with the platform's modifier for shortcuts, and Shift if asked.
Shortcut command(Key key, bool shift = false) {
    Shortcut shortcut{.key = key, .modifiers = coil::platform::commandModifier()};
    shortcut.modifiers.shift = shift;
    return shortcut;
}

} // namespace

void addActions(coil::widgets::ActionSet& actions, Editor& editor, FileCommands& files,
                coil::widgets::WidgetInspector& inspector, std::function<bool()> isBlocked,
                std::function<void()> addNode) {
    const auto add = [&actions, &isBlocked](
                         ShellAction action, std::string label, std::optional<Shortcut> shortcut,
                         std::function<void()> run, std::function<bool()> canRun = {}) {
        actions.add({.id = idOf(action),
                     .label = std::move(label),
                     .shortcut = shortcut,
                     .alternates = {},
                     .run = std::move(run),
                     .isEnabled =
                         [isBlocked, canRun = std::move(canRun)] {
                             return !isBlocked() && (!canRun || canRun());
                         },
                     .isChecked = {}});
    };
    add(ShellAction::New, "New", command(Key::N), [&files] { files.newMaterial(); });
    add(ShellAction::Open, "Open...", command(Key::O), [&files] { files.open(); });
    add(ShellAction::Save, "Save", command(Key::S), [&files] { files.save(); });
    add(ShellAction::SaveAs, "Save As...", command(Key::S, true), [&files] { files.saveAs(); });
    add(
        ShellAction::Export, "Export Image...", command(Key::E), [&files] { files.exportImage(); },
        [&files] { return files.canExport(); });
    add(
        ShellAction::CancelExport, "Cancel Export", std::nullopt,
        [&files] { files.cancelExport(); }, [&files] { return files.isExporting(); });
    add(ShellAction::Close, "Close", command(Key::W), [&files] { files.close(); });
    add(ShellAction::AddNode, "Add Node...", Shortcut{.key = Key::A, .modifiers = {.shift = true}},
        std::move(addNode));
    // Also while a dialog is open, which can then be inspected.
    actions.add({.id = idOf(ShellAction::Inspector),
                 .label = "Widget Inspector",
                 .shortcut = Shortcut{.key = Key::F12, .modifiers = {}},
                 .alternates = {},
                 .run = [&inspector] { inspector.setOpen(!inspector.isOpen()); },
                 .isEnabled = {},
                 .isChecked = [&inspector] { return inspector.isOpen(); }});

    const auto addCommand = [&actions, &editor, &isBlocked](Command what, std::string label,
                                                            std::optional<Shortcut> shortcut,
                                                            std::vector<Shortcut> alternates = {}) {
        const bool switches = what == Command::Previews || what == Command::Minimap;
        actions.add({.id = idOf(what),
                     .label = std::move(label),
                     .shortcut = shortcut,
                     .alternates = std::move(alternates),
                     .run = [&editor, what] { editor.run(what); },
                     .isEnabled = [&editor, what,
                                   isBlocked] { return !isBlocked() && editor.canRun(what); },
                     .isChecked = switches ? std::function<bool()>{[&editor, what] {
                         return editor.isOn(what);
                     }}
                                           : std::function<bool()>{}});
    };
    addCommand(Command::Undo, "Undo", command(Key::Z));
    addCommand(Command::Redo, "Redo", command(Key::Z, true));
    addCommand(Command::Duplicate, "Duplicate", command(Key::D));
    addCommand(Command::Delete, "Delete", Shortcut{.key = Key::Backspace, .modifiers = {}},
               {{.key = Key::Delete, .modifiers = {}}});
    addCommand(Command::SelectAll, "Select All", command(Key::A));
    addCommand(Command::FrameAll, "Frame All", Shortcut{.key = Key::F, .modifiers = {}});
    addCommand(Command::ActualSize, "Actual Size", command(Key::Digit0));
    addCommand(Command::ZoomIn, "Zoom In", command(Key::Up));
    addCommand(Command::ZoomOut, "Zoom Out", command(Key::Down));
    addCommand(Command::Previews, "Previews", command(Key::P));
    addCommand(Command::Minimap, "Minimap", command(Key::M, true));
}

std::vector<coil::widgets::ActionMenu> appMenus() {
    return {
        {.title = "File",
         .groups = {{idOf(ShellAction::New), idOf(ShellAction::Open)},
                    {idOf(ShellAction::Save), idOf(ShellAction::SaveAs)},
                    {idOf(ShellAction::Export), idOf(ShellAction::CancelExport)},
                    {idOf(ShellAction::Close)}}},
        {.title = "Edit",
         .groups = {{idOf(Command::Undo), idOf(Command::Redo)},
                    {idOf(ShellAction::AddNode), idOf(Command::Duplicate), idOf(Command::Delete)},
                    {idOf(Command::SelectAll)}}},
        {.title = "Window",
         .groups = {{idOf(Command::FrameAll), idOf(Command::ActualSize), idOf(Command::ZoomIn),
                     idOf(Command::ZoomOut)},
                    {idOf(Command::Previews), idOf(Command::Minimap)},
                    {idOf(ShellAction::Inspector)}}}};
}

void fillToolbar(coil::widgets::Toolbar& bar) {
    for (const auto& group : kToolGroups) {
        for (const IconFile& tool : group) {
            bar.addAction(tool.action);
        }
        bar.addSeparator();
    }
    bar.addAction(kPreviewsTool.action);
}

ToolbarIcons::ToolbarIcons(coil::widgets::Toolbar& bar, coil::render::RenderBackend& renderer,
                           Editor& editor, std::string_view folder)
    : m_bar{&bar}
    , m_renderer{&renderer} {
    const auto read = [this, &editor, folder](const IconFile& tool) {
        const std::string path = std::format("{}/{}.png", folder, tool.name);
        Expected<coil::Image> picture = editor.readPicture(path);
        if (picture) {
            m_icons.push_back(
                {.action = tool.action, .picture = std::move(*picture), .surface = {}});
        } else {
            editor.say(std::format("no icon: {}: {}", path, picture.error()));
        }
    };
    for (const auto& group : kToolGroups) {
        for (const IconFile& tool : group) {
            read(tool);
        }
    }
    read(kPreviewsTool);
}

Expected<void> ToolbarIcons::update(float scale) {
    const auto side = static_cast<std::uint32_t>(std::lround(kIconSide * scale));
    if (side == m_side || side == 0) {
        return {};
    }
    if (const Expected<void> released = release(); !released) {
        return released;
    }
    const coil::render::SurfaceSize size{.width = side, .height = side};
    m_side = side;
    for (Icon& icon : m_icons) {
        const Expected<coil::render::SurfaceId> surface = m_renderer->createSurface(size);
        if (!surface) {
            return std::unexpected{surface.error()};
        }
        icon.surface = *surface;
        if (const Expected<void> written =
                m_renderer->writeSurface(icon.surface, resized(icon.picture, side, side));
            !written) {
            return written;
        }
        if (coil::widgets::ToolButton* const button = m_bar->button(icon.action)) {
            button->setPicture({.surface = icon.surface, .size = size, .pixelsPerDip = scale});
        }
    }
    return {};
}

Expected<void> ToolbarIcons::release() {
    Expected<void> outcome;
    for (Icon& icon : m_icons) {
        const coil::render::SurfaceId surface = std::exchange(icon.surface, {});
        if (surface == coil::render::SurfaceId{}) {
            continue;
        }
        if (const Expected<void> gone = m_renderer->destroySurface(surface); !gone && outcome) {
            outcome = gone;
        }
    }
    m_side = 0;
    return outcome;
}

UnsavedPrompt::UnsavedPrompt(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                             coil::widgets::AlertDialogStyle style, coil::core::Widget& root)
    : m_context{&context}
    , m_shaper{&shaper}
    , m_style{style}
    , m_root{&root} {}

void UnsavedPrompt::ask(const std::string& name, std::function<void(UnsavedChoice)> answer) {
    if (!isOpen()) {
        m_name = name;
        m_answer = std::move(answer);
    }
}

Expected<void> UnsavedPrompt::update(coil::core::IntentRouter& router,
                                     coil::core::WidgetHandle after) {
    if (m_dismissed) {
        const std::optional<std::size_t> chosen = m_dialog->choice();
        m_root->removeChild(*std::exchange(m_dialog, nullptr));
        m_dismissed = false;
        if (const Expected<void> focused = router.setFocus(after); !focused) {
            return focused;
        }
        // Escape is the same as Cancel. The answer may ask again.
        const auto answer = std::exchange(m_answer, {});
        answer(chosen ? static_cast<UnsavedChoice>(*chosen) : UnsavedChoice::Cancel);
    }
    if (m_name.empty()) {
        return {};
    }
    const std::string name = std::exchange(m_name, {});
    Expected<std::unique_ptr<coil::widgets::AlertDialog>> dialog =
        coil::widgets::AlertDialog::create(
            *m_context, *m_shaper, m_style, std::format("Save the changes to {}?", name),
            "If you don't save them, they are lost.",
            std::vector<std::string>{kUnsavedButtons.begin(), kUnsavedButtons.end()});
    if (!dialog) {
        return std::unexpected{dialog.error()};
    }
    m_dialog = &m_root->addChild(std::move(*dialog));
    m_dialog->setOnDismiss([this] { m_dismissed = true; });
    return router.setFocus(m_dialog->okButton().handle());
}

} // namespace material_editor
