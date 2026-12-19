#include "sdl_file_dialogs.hpp"

#include <coil/foundation/error.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/platform/window_system.hpp>

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>

#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace coil::platform_sdl3 {

/// Outcomes on their way from SDL's thread to the UI thread.
struct SdlFileDialogs::Inbox {
    std::mutex mutex;
    std::vector<platform::FileDialogResult> results;
};

/// One dialog being shown: what SDL reads until it reports the outcome, and where that goes.
struct SdlFileDialogs::Pending {
    platform::FileDialogId id;
    std::shared_ptr<Inbox> inbox;
    void (*wake)() = nullptr;
    std::string location;
    std::vector<std::string> names;
    std::vector<std::string> patterns; ///< Extensions joined with ';'.
    std::vector<SDL_DialogFileFilter> filters;
};

SdlFileDialogs::SdlFileDialogs(std::function<SDL_Window*(platform::WindowId)> windowOf,
                               void (*wake)(), SdlDialogFunctions functions)
    : m_windowOf{std::move(windowOf)}
    , m_wake{wake}
    , m_functions{functions}
    , m_inbox{std::make_shared<Inbox>()} {}

Expected<platform::FileDialogId> SdlFileDialogs::show(platform::WindowId window,
                                                      const platform::FileDialogDesc& desc) {
    SDL_Window* const parent = m_windowOf(window);
    if (parent == nullptr) {
        return makeUnexpected(ErrorCode::NotFound,
                              std::format("no window with id {}", window.value));
    }
    const platform::FileDialogId id{.value = m_nextId++};
    auto pending = std::make_unique<Pending>(
        Pending{.id = id, .inbox = m_inbox, .wake = m_wake, .location = desc.location});
    for (const platform::FileType& type : desc.types) {
        std::string pattern;
        for (const std::string& extension : type.extensions) {
            pattern += pattern.empty() ? extension : ";" + extension;
        }
        pending->names.push_back(type.name);
        pending->patterns.push_back(std::move(pattern));
    }
    // Only now: adding strings may move those before them.
    for (std::size_t i = 0; i < pending->names.size(); ++i) {
        pending->filters.push_back(SDL_DialogFileFilter{
            .name = pending->names.at(i).c_str(), .pattern = pending->patterns.at(i).c_str()});
    }
    const char* const location = pending->location.empty() ? nullptr : pending->location.c_str();
    const SDL_DialogFileFilter* const filters =
        pending->filters.empty() ? nullptr : pending->filters.data();
    const int count = static_cast<int>(pending->filters.size());
    // SDL calls finished() exactly once, which takes the Pending back.
    Pending* const given = pending.release();
    if (desc.kind == platform::FileDialogKind::Open) {
        m_functions.open(&SdlFileDialogs::finished, given, parent, filters, count, location,
                         desc.severalFiles);
    } else if (desc.kind == platform::FileDialogKind::PickFolder) {
        m_functions.openFolder(&SdlFileDialogs::finished, given, parent, location, desc.severalFiles);
    } else {
        m_functions.save(&SdlFileDialogs::finished, given, parent, filters, count, location);
    }
    return id;
}

std::vector<platform::FileDialogResult> SdlFileDialogs::pollResults() {
    const std::scoped_lock lock{m_inbox->mutex};
    return std::exchange(m_inbox->results, {});
}

void SdlFileDialogs::finished(void* pending, const char* const* files, int /*filter*/) {
    const std::unique_ptr<Pending> dialog{static_cast<Pending*>(pending)};
    platform::FileDialogResult result{.dialog = dialog->id, .paths = std::vector<std::string>{}};
    if (files == nullptr) {
        result.paths = makeUnexpected(
            ErrorCode::Unavailable, std::format("cannot show the file dialog: {}", SDL_GetError()));
    } else {
        for (const char* const* file = files; *file != nullptr; file = std::next(file)) {
            result.paths->emplace_back(*file);
        }
    }
    {
        const std::scoped_lock lock{dialog->inbox->mutex};
        dialog->inbox->results.push_back(std::move(result));
    }
    dialog->wake();
}

} // namespace coil::platform_sdl3
