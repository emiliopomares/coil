#pragma once

#include "document.hpp"
#include "editor.hpp"
#include "export_image.hpp"
#include "material_graph.hpp"

#include <coil/core/command_router.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/platform/window_system.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace material_editor {

/// Reads and writes whole text files: the disk in the shipped app, a map in tests.
struct FileAccess {
    std::function<coil::foundation::Expected<std::string>(const std::string& path)> read;
    std::function<coil::foundation::Expected<void>(const std::string& path,
                                                   const std::string& text)>
        write;
    ImageWriter writeImage; ///< A PNG picture.
};

/// What to do with changes that are not saved.
enum class UnsavedChoice : std::uint8_t { Discard, Cancel, Save };

/// Asks about the changes to the material `name`, and tells the answer later.
using AskUnsaved =
    std::function<void(const std::string& name, std::function<void(UnsavedChoice)> answer)>;

/// The commands of the File menu. Those that would lose changes ask first. Files are chosen in the
/// platform's dialogs, so most commands end in a later poll(). UI thread only.
class FileCommands {
public:
    struct Services {
        FileAccess files;
        coil::core::CommandRouter* commands = nullptr;  ///< Runs kExportCommand.
        coil::platform::FileDialogs* dialogs = nullptr; ///< None: files cannot be chosen.
        coil::platform::WindowId window;
        AskUnsaved ask;
        std::function<void()> quit;
    };

    /// Borrows everything, which must outlive it.
    FileCommands(Document& document, Editor& editor, Services services);

    void newMaterial();
    void open();
    void save();
    void saveAs();
    /// Writes the picture of the editor's nodeToExport() to a PNG file, while the user goes on.
    void exportImage();
    void cancelExport() const;
    [[nodiscard]] bool canExport() const;
    [[nodiscard]] bool isExporting() const;
    /// Closes the application.
    void close();
    /// Lets the user choose a picture for Image node `id`.
    void choosePicture(NodeId id);

    /// Takes the answers of dialogs. Call after each wait for events.
    void poll();

    /// Whether a dialog is waiting for the user.
    [[nodiscard]] bool isWaiting() const noexcept { return m_dialog.has_value(); }

private:
    using Then = std::function<void()>;
    using TakePath = std::function<void(const std::string& path)>;

    struct Dialog {
        coil::platform::FileDialogId id;
        TakePath take;
    };

    /// Runs `then` once no change would be lost, or not at all if the user cancels.
    void guard(Then then);
    /// Saves, choosing a file if it has none yet, and then runs `then` (may be empty).
    void saveThen(const Then& then);
    void saveAsThen(Then then);
    [[nodiscard]] bool writeTo(const std::string& path);
    void exportTo(const std::string& path, NodeId node);
    void openFile(const std::string& path);
    void choose(const coil::platform::FileDialogDesc& desc, TakePath take);

    Document* m_document;
    Editor* m_editor;
    Services m_services;
    std::optional<Dialog> m_dialog;
};

/// What the document is called: its file's name, or "Untitled".
[[nodiscard]] std::string nameOf(const Document& document);

} // namespace material_editor
