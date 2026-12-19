#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/platform/window_system.hpp>

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_video.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace coil::platform_sdl3 {

/// The SDL functions that show dialogs; tests replace them.
struct SdlDialogFunctions {
    decltype(&SDL_ShowOpenFileDialog) open = &SDL_ShowOpenFileDialog;
    decltype(&SDL_ShowSaveFileDialog) save = &SDL_ShowSaveFileDialog;
    decltype(&SDL_ShowOpenFolderDialog) openFolder = &SDL_ShowOpenFolderDialog;
};

/// The operating system's file dialogs through SDL (ADR-0021). SDL may report an outcome on
/// another thread, and after this object is gone; both are harmless.
class SdlFileDialogs final : public platform::FileDialogs {
public:
    /// `windowOf` gives the SDL window of a live window, or nullptr. `wake` ends a wait for events;
    /// it is called on the thread that SDL reports from.
    SdlFileDialogs(std::function<SDL_Window*(platform::WindowId)> windowOf, void (*wake)(),
                   SdlDialogFunctions functions = {});

    [[nodiscard]] Expected<platform::FileDialogId>
    show(platform::WindowId window, const platform::FileDialogDesc& desc) override;
    [[nodiscard]] std::vector<platform::FileDialogResult> pollResults() override;

private:
    struct Inbox;
    struct Pending;

    /// SDL's callback for both kinds of dialog; `pending` is a Pending that it deletes.
    static void finished(void* pending, const char* const* files, int filter);

    std::function<SDL_Window*(platform::WindowId)> m_windowOf;
    void (*m_wake)();
    SdlDialogFunctions m_functions;
    std::shared_ptr<Inbox> m_inbox; ///< Shared with the dialogs being shown.
    std::uint64_t m_nextId = 1;
};

} // namespace coil::platform_sdl3
