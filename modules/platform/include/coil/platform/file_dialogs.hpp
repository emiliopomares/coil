#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/window_system.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace coil::platform {

/// A kind of file that a dialog offers, e.g. {"PNG pictures", {"png"}}.
struct FileType {
    std::string name;
    std::vector<std::string> extensions; ///< Without the dot.
};

enum class FileDialogKind : std::uint8_t {
    Open,       ///< Picks files that exist.
    Save,       ///< Picks where to write a file; the dialog asks before replacing one.
    PickFolder, ///< Picks an existing folder.
};

struct FileDialogDesc {
    FileDialogKind kind = FileDialogKind::Open;
    std::vector<FileType> types; ///< None: any file.
    std::string location;        ///< The folder (ending in '/') or file to start at, or empty.
    bool severalFiles = false;   ///< Lets the user pick more than one file to open.
};

/// Identifies one shown dialog; never reused by the same FileDialogs.
struct FileDialogId {
    std::uint64_t value = 0;

    friend constexpr bool operator==(FileDialogId, FileDialogId) = default;
};

/// What became of a dialog: the files picked (UTF-8), none if the user cancelled it, or why it
/// could not be shown.
struct FileDialogResult {
    FileDialogId dialog;
    Expected<std::vector<std::string>> paths;
};

/// Port: the operating system's file dialogs (ADR-0021). Used from the UI thread.
class FileDialogs {
public:
    virtual ~FileDialogs() = 0;

    FileDialogs(const FileDialogs&) = delete;
    FileDialogs& operator=(const FileDialogs&) = delete;
    FileDialogs(FileDialogs&&) = delete;
    FileDialogs& operator=(FileDialogs&&) = delete;

    /// Shows a dialog for window `window` and returns at once. Its outcome comes from
    /// pollResults() later, and ends a wait for events. Fails with NotFound for an unknown window.
    [[nodiscard]] virtual Expected<FileDialogId> show(WindowId window,
                                                      const FileDialogDesc& desc) = 0;

    /// The outcomes since the previous call: one for every dialog that show() returned.
    [[nodiscard]] virtual std::vector<FileDialogResult> pollResults() = 0;

protected:
    FileDialogs() = default;
};

} // namespace coil::platform
