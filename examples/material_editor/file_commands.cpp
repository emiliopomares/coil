#include "file_commands.hpp"

#include "document.hpp"
#include "editor.hpp"
#include "export_image.hpp"
#include "image_library.hpp"
#include "material_file.hpp"
#include "material_graph.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/foundation/value.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/widgets/notification_layer.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace material_editor {

namespace {

using coil::foundation::Expected;
using coil::platform::FileDialogDesc;
using coil::platform::FileDialogKind;
using coil::widgets::NotificationKind;

/// Where the dialogs about `document` start: in its folder, if it has one.
std::string locationOf(const Document& document) {
    const std::string folder{folderOf(document.path())};
    return folder.empty() ? std::string{} : folder + "/";
}

FileDialogDesc materialDialog(FileDialogKind kind, std::string location) {
    return {.kind = kind,
            .types = {{.name = "Coil materials", .extensions = {std::string{kMaterialExtension}}}},
            .location = std::move(location)};
}

} // namespace

std::string nameOf(const Document& document) {
    return document.path().empty() ? "Untitled" : std::string{fileNameOf(document.path())};
}

FileCommands::FileCommands(Document& document, Editor& editor, Services services)
    : m_document{&document}
    , m_editor{&editor}
    , m_services{std::move(services)} {}

void FileCommands::guard(Then then) {
    if (!m_document->isModified()) {
        then();
        return;
    }
    m_services.ask(nameOf(*m_document), [this, then = std::move(then)](UnsavedChoice choice) {
        if (choice == UnsavedChoice::Save) {
            saveThen(then);
        } else if (choice == UnsavedChoice::Discard) {
            then();
        }
    });
}

void FileCommands::newMaterial() {
    guard([this] {
        m_document->reset({}, m_document->library(), {});
        m_editor->say("new material");
    });
}

void FileCommands::open() {
    guard([this] {
        choose(materialDialog(FileDialogKind::Open, locationOf(*m_document)),
               [this](const std::string& path) { openFile(path); });
    });
}

void FileCommands::save() {
    saveThen({});
}

void FileCommands::saveAs() {
    saveAsThen({});
}

void FileCommands::exportImage() {
    const std::optional<NodeId> node = m_editor->nodeToExport();
    if (!node || isExporting()) {
        return;
    }
    const std::string name = nameOf(*m_document);
    choose({.kind = FileDialogKind::Save,
            .types = {{.name = "PNG pictures", .extensions = {"png"}}},
            .location = std::format("{}{}.png", locationOf(*m_document),
                                    std::string_view{name}.substr(0, name.rfind('.')))},
           [this, node = *node](const std::string& path) {
               exportTo(isPng(path) ? path : path + ".png", node);
           });
}

void FileCommands::exportTo(const std::string& path, NodeId node) {
    using coil::foundation::Value;
    const std::string name{fileNameOf(path)};
    const Expected<void> started = m_services.commands->send(
        {.id = std::string{kExportCommand},
         .args = Value{Value::Map{{"path", Value{path}},
                                  {"node", Value{std::int64_t{node}}},
                                  {"side", Value{std::int64_t{kExportSide}}}}}},
        [this, name = name](const Expected<Value>& outcome) {
            if (outcome) {
                m_editor->announce(
                    NotificationKind::Success,
                    std::format("exported: {} ({} x {})", name, kExportSide, kExportSide));
            } else if (outcome.error().code() == coil::foundation::ErrorCode::Cancelled) {
                m_editor->say(std::format("not exported: {}: cancelled", name));
            } else {
                m_editor->announce(NotificationKind::Error,
                                   std::format("not exported: {}: {}", name, outcome.error()));
            }
        });
    m_editor->say(started ? std::format("exporting: {}", name)
                          : std::format("not exported: {}: {}", name, started.error()));
}

void FileCommands::cancelExport() const {
    m_services.commands->cancel(kExportCommand);
}

bool FileCommands::canExport() const {
    return !isExporting() && m_editor->nodeToExport().has_value();
}

bool FileCommands::isExporting() const {
    return m_services.commands->isRunning(kExportCommand);
}

void FileCommands::close() {
    guard(m_services.quit);
}

void FileCommands::choosePicture(NodeId id) {
    choose({.kind = FileDialogKind::Open,
            .types = {{.name = "PNG pictures", .extensions = {"png"}}},
            .location = {}},
           [this, id](const std::string& path) { m_editor->importImages({path}, {}, id); });
}

void FileCommands::saveThen(const Then& then) {
    if (m_document->path().empty()) {
        saveAsThen(then);
    } else if (writeTo(m_document->path()) && then) {
        then();
    }
}

void FileCommands::saveAsThen(Then then) {
    std::string location = m_document->path();
    if (location.empty()) {
        location = std::format("{}.{}", nameOf(*m_document), kMaterialExtension);
    }
    choose(materialDialog(FileDialogKind::Save, std::move(location)),
           [this, then = std::move(then)](const std::string& chosen) {
               const std::string ending = std::format(".{}", kMaterialExtension);
               if (writeTo(chosen.ends_with(ending) ? chosen : chosen + ending) && then) {
                   then();
               }
           });
}

bool FileCommands::writeTo(const std::string& path) {
    const Expected<std::string> text =
        writeMaterial(m_document->graph(), m_document->library(), folderOf(path));
    const Expected<void> written =
        text ? m_services.files.write(path, *text) : std::unexpected{text.error()};
    if (!written) {
        m_editor->announce(NotificationKind::Error,
                           std::format("not saved: {}: {}", fileNameOf(path), written.error()));
        return false;
    }
    m_document->markSaved(path);
    m_editor->announce(NotificationKind::Success, std::format("saved: {}", fileNameOf(path)));
    return true;
}

void FileCommands::openFile(const std::string& path) {
    const Expected<std::string> text = m_services.files.read(path);
    // Pictures are added to a copy of the library, so that their ids stay unique (see ImageLibrary)
    // and a file that cannot be read leaves nothing behind.
    ImageLibrary library = m_document->library();
    std::size_t missing = 0;
    Expected<MaterialGraph> graph =
        text ? readMaterial(*text, folderOf(path),
                            [this, &library, &missing](const std::string& picture) {
                                Expected<coil::Image> image = m_editor->readPicture(picture);
                                if (!image) {
                                    // Kept by name, so that saving does not forget it.
                                    ++missing;
                                    image = missingPicture();
                                }
                                return library.add(picture, *image);
                            })
             : std::unexpected{text.error()};
    if (!graph) {
        m_editor->announce(NotificationKind::Error,
                           std::format("not opened: {}: {}", fileNameOf(path), graph.error()));
        return;
    }
    m_document->reset(std::move(*graph), std::move(library), path);
    m_editor->run(Command::FrameAll);
    if (missing == 0) {
        m_editor->say(std::format("opened: {}", fileNameOf(path)));
    } else {
        m_editor->announce(NotificationKind::Warning,
                           std::format("opened: {}, but {} of its pictures cannot be read",
                                       fileNameOf(path), missing));
    }
}

void FileCommands::choose(const FileDialogDesc& desc, TakePath take) {
    if (m_services.dialogs == nullptr) {
        m_editor->say("this platform has no file dialogs");
        return;
    }
    if (m_dialog) {
        return; // One at a time.
    }
    const auto shown = m_services.dialogs->show(m_services.window, desc);
    if (!shown) {
        m_editor->announce(NotificationKind::Error,
                           std::format("cannot show the files: {}", shown.error()));
        return;
    }
    m_dialog = Dialog{.id = *shown, .take = std::move(take)};
}

void FileCommands::poll() {
    if (m_services.dialogs == nullptr) {
        return;
    }
    for (const coil::platform::FileDialogResult& result : m_services.dialogs->pollResults()) {
        if (!m_dialog || m_dialog->id != result.dialog) {
            continue;
        }
        // Forgotten first, since taking the path may show another dialog.
        const TakePath take = std::exchange(m_dialog, std::nullopt).value_or(Dialog{}).take;
        if (!result.paths) {
            m_editor->announce(NotificationKind::Error,
                               std::format("cannot choose a file: {}", result.paths.error()));
        } else if (!result.paths->empty()) {
            take(result.paths->front());
        }
    }
}

} // namespace material_editor
