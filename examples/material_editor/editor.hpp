#pragma once

#include "canvas.hpp"
#include "document.hpp"
#include "evaluator.hpp"
#include "material_graph.hpp"
#include "preview_surfaces.hpp"
#include "shell.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/notification_layer.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace material_editor {

/// Reads the picture in a file: PNG files in the shipped app, a fake in tests.
using ImageLoader = std::function<coil::foundation::Expected<coil::Image>(const std::string& path)>;

/// What the user can do besides editing on the canvas itself. Toolbar, menus and context menus all
/// go through these.
enum class Command : std::uint8_t {
    Undo,
    Redo,
    Duplicate,
    Delete,
    SelectAll,
    FrameAll,
    ActualSize,
    ZoomIn,
    ZoomOut,
    Previews, ///< Shows or hides the nodes' previews.
    Minimap,  ///< Shows or hides the minimap.
};

/// The editor's widgets that the controller works with.
struct EditorViews {
    MaterialCanvas* canvas = nullptr;
    StatusBar* status = nullptr;
    coil::widgets::ContextMenu* menu = nullptr;
    coil::widgets::NotificationLayer* notifications = nullptr;
};

/// The material editor's behaviour: runs commands, opens the context menus, imports pictures, and
/// keeps the previews up to date. UI thread only.
class Editor {
public:
    /// The size previews are computed at, in pixels.
    static constexpr std::uint32_t kPreviewPixels = 256;

    /// Borrows everything, which must outlive the editor. Each thing the user does is written to
    /// `log`, one line each, and shown in the status bar.
    Editor(Document& document, EditorViews views, coil::render::RenderBackend& renderer,
           ImageLoader loadImage, std::ostream& log);

    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;
    Editor(Editor&&) = delete;
    Editor& operator=(Editor&&) = delete;
    ~Editor() = default;

    /// Whether `command` would do something now.
    [[nodiscard]] bool canRun(Command command) const;
    /// Whether a Previews or Minimap command is switched on.
    [[nodiscard]] bool isOn(Command command) const;
    /// Runs `command`; nothing if !canRun(command).
    void run(Command command);

    /// The node whose picture Export writes: the selected one, or the material if it is not just
    /// one. None if there is neither.
    [[nodiscard]] std::optional<NodeId> nodeToExport() const;

    /// Opens the menu of nodes to add at `at` (window DIPs). The node goes there, connected to
    /// `wire` if given; then only nodes that can take it are offered.
    void openAddMenu(coil::foundation::Point at, std::optional<Port> wire);

    /// Loads the PNG files among `paths`: the first into Image node `onto` if given, the others
    /// into new Image nodes around canvas point `at`. Says why for each it could not load.
    void importImages(const std::vector<std::string>& paths, coil::foundation::Point at,
                      std::optional<NodeId> onto);

    /// Computes what changed and brings the visible previews up to date, for a display of `scale`
    /// pixels per DIP. Call before each frame is painted.
    [[nodiscard]] coil::foundation::Expected<void> prepareFrame(float scale);

    /// Destroys the previews' surfaces; call once frames have stopped.
    [[nodiscard]] coil::foundation::Expected<void> release();

    [[nodiscard]] const Evaluator& evaluator() const noexcept { return m_evaluator; }

    /// The PNG picture in `path`. Fails with InvalidArgument if it is not one by its name, and as
    /// the loader does.
    [[nodiscard]] coil::foundation::Expected<coil::Image>
    readPicture(const std::string& path) const;

    /// What to do when the user wants to choose a picture for an Image node (by default, the editor
    /// says that one can be dropped on it).
    void setChoosePicture(std::function<void(NodeId)> choose);

    /// Adds the PNG picture in `path` to the document; says so, or why it could not.
    [[nodiscard]] std::optional<ImageId> loadPicture(const std::string& path);

    /// Writes `line` to the log and the status bar.
    void say(std::string line);

    /// Says what the user must not miss: also in a notification.
    void announce(coil::widgets::NotificationKind kind, const std::string& line);

private:
    void openNodeMenu(coil::foundation::Point at);
    void openMenu(coil::foundation::Point at, std::vector<coil::widgets::MenuItem> items);
    void documentChanged();
    void showInfo();

    Document* m_document;
    EditorViews m_views;
    Evaluator m_evaluator{kPreviewPixels};
    PreviewSurfaces m_surfaces;
    ImageLoader m_loadImage;
    std::function<void(NodeId)> m_choosePicture;
    std::ostream* m_log;
};

/// Whether `path` names a PNG file by its extension (any case).
[[nodiscard]] bool isPng(std::string_view path);

} // namespace material_editor
