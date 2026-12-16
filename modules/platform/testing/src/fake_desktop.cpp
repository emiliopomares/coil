#include <coil/foundation/error.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/testing/fake_desktop.hpp>
#include <coil/platform/window_system.hpp>

#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::platform::testing {

void FakeMenuBar::setMenus(std::vector<Menu> menus) {
    m_menus = std::move(menus);
}

std::vector<MenuCommand> FakeMenuBar::pollChosen() {
    return std::exchange(m_chosen, {});
}

const MenuEntry* FakeMenuBar::find(std::string_view title, std::string_view label) const {
    const auto menu = std::ranges::find(m_menus, title, &Menu::title);
    if (menu == m_menus.end()) {
        return nullptr;
    }
    const auto entry = std::ranges::find(menu->entries, label, &MenuEntry::label);
    return entry == menu->entries.end() ? nullptr : &*entry;
}

Expected<void> FakeMenuBar::choose(std::string_view title, std::string_view label) {
    const MenuEntry* const entry = find(title, label);
    if (entry == nullptr) {
        return makeUnexpected(ErrorCode::NotFound, std::format("no entry {} > {}", title, label));
    }
    if (!entry->enabled) {
        return makeUnexpected(ErrorCode::Unavailable,
                              std::format("{} > {} is disabled", title, label));
    }
    m_chosen.push_back(entry->command);
    return {};
}

Expected<FileDialogId> FakeFileDialogs::show(WindowId window, const FileDialogDesc& desc) {
    const FileDialogId id{.value = m_nextId++};
    m_open.push_back(Shown{.id = id, .window = window, .desc = desc});
    return id;
}

std::vector<FileDialogResult> FakeFileDialogs::pollResults() {
    return std::exchange(m_results, {});
}

Expected<void> FakeFileDialogs::answer(Expected<std::vector<std::string>> paths) {
    if (m_open.empty()) {
        return makeUnexpected(ErrorCode::NotFound, "no file dialog is open");
    }
    m_results.push_back(FileDialogResult{.dialog = m_open.front().id, .paths = std::move(paths)});
    m_open.erase(m_open.begin());
    return {};
}

} // namespace coil::platform::testing
