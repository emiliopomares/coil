// File dialogs through SDL (ADR-0021), with stand-ins for the SDL functions that show them.
#include "../src/sdl_file_dialogs.hpp"

#include <coil/foundation/error.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/platform/window_system.hpp>

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>

#include <gtest/gtest.h>

#include <array>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using coil::ErrorCode;
using coil::platform::FileDialogKind;
using coil::platform::WindowId;
using coil::platform_sdl3::SdlFileDialogs;

/// What SDL was last asked for, and how often the event wait was ended.
struct Call {
    SDL_DialogFileCallback callback = nullptr;
    void* userdata = nullptr;
    std::vector<std::pair<std::string, std::string>> filters;
    std::string location;
    bool several = false;
    bool save = false;
    int wakes = 0;
};

/// SDL's functions take no context of the test's, so their stand-ins meet it here.
Call& lastCall() {
    static Call call;
    return call;
}

std::vector<std::pair<std::string, std::string>> copied(const SDL_DialogFileFilter* filters,
                                                        int count) {
    std::vector<std::pair<std::string, std::string>> copies;
    for (int i = 0; i < count; ++i) {
        const SDL_DialogFileFilter& filter = *std::next(filters, i);
        copies.emplace_back(filter.name, filter.pattern);
    }
    return copies;
}

void showOpen(SDL_DialogFileCallback callback, void* userdata, SDL_Window* /*window*/,
              const SDL_DialogFileFilter* filters, int count, const char* location, bool several) {
    lastCall().callback = callback;
    lastCall().userdata = userdata;
    lastCall().filters = copied(filters, count);
    lastCall().location = location == nullptr ? "" : location;
    lastCall().several = several;
    lastCall().save = false;
}

void showSave(SDL_DialogFileCallback callback, void* userdata, SDL_Window* window,
              const SDL_DialogFileFilter* filters, int count, const char* location) {
    showOpen(callback, userdata, window, filters, count, location, false);
    lastCall().save = true;
}

/// Reports `files` (none: an error) as the outcome of the dialog last shown.
void finish(const std::vector<const char*>* files) {
    ASSERT_NE(lastCall().callback, nullptr);
    lastCall().callback(lastCall().userdata, files == nullptr ? nullptr : files->data(), -1);
}

/// A hidden window of SDL's dummy video driver, which needs no display.
class DummyWindow {
public:
    DummyWindow() {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        EXPECT_TRUE(SDL_InitSubSystem(SDL_INIT_VIDEO));
        m_window = SDL_CreateWindow("", 1, 1, SDL_WINDOW_HIDDEN);
        EXPECT_NE(m_window, nullptr);
    }

    ~DummyWindow() {
        SDL_DestroyWindow(m_window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    DummyWindow(const DummyWindow&) = delete;
    DummyWindow& operator=(const DummyWindow&) = delete;
    DummyWindow(DummyWindow&&) = delete;
    DummyWindow& operator=(DummyWindow&&) = delete;

    [[nodiscard]] SDL_Window* get() const { return m_window; }

private:
    SDL_Window* m_window = nullptr;
};

/// Dialogs for one window, number 1.
std::unique_ptr<SdlFileDialogs> makeDialogs() {
    lastCall() = Call{};
    return std::make_unique<SdlFileDialogs>(
        [window = std::make_shared<DummyWindow>()](WindowId id) {
            return id.value == 1 ? window->get() : nullptr;
        },
        [] { ++lastCall().wakes; },
        coil::platform_sdl3::SdlDialogFunctions{.open = &showOpen, .save = &showSave});
}

TEST(SdlFileDialogs, PassesOnWhatToShow) {
    const auto dialogs = makeDialogs();
    EXPECT_TRUE(
        dialogs
            ->show({.value = 1}, {.kind = FileDialogKind::Open,
                                  .types = {{.name = "Pictures", .extensions = {"png", "jpg"}},
                                            {.name = "Text", .extensions = {"txt"}}},
                                  .location = "/pictures/",
                                  .severalFiles = true})
            .has_value());
    EXPECT_EQ(lastCall().filters, (std::vector<std::pair<std::string, std::string>>{
                                      {"Pictures", "png;jpg"}, {"Text", "txt"}}));
    EXPECT_EQ(lastCall().location, "/pictures/");
    EXPECT_TRUE(lastCall().several);
    EXPECT_FALSE(lastCall().save);
    finish(nullptr);
    EXPECT_TRUE(dialogs->show({.value = 1}, {.kind = FileDialogKind::Save}).has_value());
    EXPECT_TRUE(lastCall().save);
    EXPECT_TRUE(lastCall().filters.empty());
    finish(nullptr);
}

TEST(SdlFileDialogs, ReportsFilesCancelAndErrorsOnce) {
    const auto dialogs = makeDialogs();
    const std::vector<const char*> two{"/a.png", "/b.png", nullptr};
    const std::vector<const char*> none{nullptr};
    std::vector<coil::platform::FileDialogId> ids;
    for (const std::vector<const char*>* outcome :
         std::array<const std::vector<const char*>*, 3>{&two, &none, nullptr}) {
        ids.push_back(dialogs->show({.value = 1}, {}).value_or(coil::platform::FileDialogId{}));
        EXPECT_TRUE(dialogs->pollResults().empty()) << "not answered yet";
        finish(outcome);
        const auto results = dialogs->pollResults();
        ASSERT_EQ(results.size(), 1U);
        EXPECT_EQ(results.front().dialog, ids.back());
        EXPECT_EQ(results.front().paths.has_value(), outcome != nullptr);
        EXPECT_EQ(results.front().paths.value_or(std::vector<std::string>{}).size(),
                  outcome == &two ? 2U : 0U);
    }
    EXPECT_NE(ids.front(), ids.back());
    EXPECT_EQ(lastCall().wakes, 3);
    EXPECT_TRUE(dialogs->pollResults().empty());
}

TEST(SdlFileDialogs, AnOutcomeMayComeFromAnotherThreadOrTooLate) {
    auto dialogs = makeDialogs();
    const std::vector<const char*> file{"/a.png", nullptr};
    EXPECT_TRUE(dialogs->show({.value = 1}, {}).has_value());
    std::jthread{[&file] { finish(&file); }}.join();
    EXPECT_EQ(dialogs->pollResults().size(), 1U);
    EXPECT_TRUE(dialogs->show({.value = 1}, {}).has_value());
    dialogs.reset();
    finish(&file);
    EXPECT_EQ(lastCall().wakes, 2) << "nobody is left to tell, and nothing breaks";
}

TEST(SdlFileDialogs, UnknownWindowsAreNotFound) {
    const auto dialogs = makeDialogs();
    EXPECT_EQ(dialogs->show({.value = 2}, {}).error().code(), ErrorCode::NotFound);
    EXPECT_EQ(lastCall().callback, nullptr);
}

} // namespace
