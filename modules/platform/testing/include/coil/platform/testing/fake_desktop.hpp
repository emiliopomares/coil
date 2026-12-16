#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coil::platform::testing {

/// A menu bar without a desktop: keeps the menus and lets tests choose entries.
class FakeMenuBar final : public MenuBar {
public:
    void setMenus(std::vector<Menu> menus) override;
    [[nodiscard]] std::vector<MenuCommand> pollChosen() override;

    [[nodiscard]] const std::vector<Menu>& menus() const noexcept { return m_menus; }

    /// The entry `label` of menu `title`, or nullptr.
    [[nodiscard]] const MenuEntry* find(std::string_view title, std::string_view label) const;

    /// Test control: chooses an entry as the user would. Fails with NotFound if there is none, and
    /// with Unavailable if it is disabled.
    [[nodiscard]] Expected<void> choose(std::string_view title, std::string_view label);

private:
    std::vector<Menu> m_menus;
    std::vector<MenuCommand> m_chosen;
};

/// File dialogs without a desktop: records the dialogs shown and lets tests answer them.
class FakeFileDialogs final : public FileDialogs {
public:
    struct Shown {
        FileDialogId id;
        WindowId window;
        FileDialogDesc desc;
    };

    [[nodiscard]] Expected<FileDialogId> show(WindowId window, const FileDialogDesc& desc) override;
    [[nodiscard]] std::vector<FileDialogResult> pollResults() override;

    /// The dialogs not answered yet, oldest first.
    [[nodiscard]] const std::vector<Shown>& open() const noexcept { return m_open; }

    /// Test control: answers the oldest open dialog: with the files picked, none for Cancel, or an
    /// error. Fails with NotFound if none is open.
    [[nodiscard]] Expected<void> answer(Expected<std::vector<std::string>> paths);

private:
    std::vector<Shown> m_open;
    std::vector<FileDialogResult> m_results;
    std::uint64_t m_nextId = 1;
};

} // namespace coil::platform::testing
