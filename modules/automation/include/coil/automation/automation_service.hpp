#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/command_router.hpp>
#include <coil/core/property_store.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/input_source.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::automation {

/// What to do to a widget (perform). Everything is done as input from a virtual device, through
/// the same path as a real mouse and keyboard, so it behaves as if a user did it (ADR-0015).
enum class ActionKind : std::uint8_t {
    Click,       ///< Press and release the primary button at `at`, else the widget's middle.
    DoubleClick, ///< Two clicks, the second counted as a double click.
    RightClick,  ///< Press and release the secondary button: what a context menu opens on.
    Focus,       ///< Give it the keyboard focus, if it can take it.
    Type,        ///< Focus it, then type `text`.
    Key,         ///< Focus it, then press and release `key` with `modifiers`.
    Scroll,      ///< Scroll by `deltaX`, `deltaY` wheel steps at `at` or its middle.
    Hover,       ///< Move the pointer to `at` or its middle.
    DragTo,      ///< Press `button` at `at` or its middle, move to `to` (root DIPs), release.
};

struct Action {
    ActionKind kind = ActionKind::Click;
    std::string text;
    platform::Key key = platform::Key::Enter;
    /// Held for Key, and for the presses of Click, DoubleClick, RightClick and DragTo (e.g.
    /// Shift to pan or to add to a selection).
    platform::KeyModifiers modifiers{};
    float deltaX = 0.0F;
    float deltaY = 0.0F;
    foundation::Point to;
    /// Where pointer actions happen (root DIPs), in place of the widget's middle. It must lie in
    /// the widget's bounds, as the snapshot gives them.
    std::optional<foundation::Point> at;
    /// The button DragTo holds.
    platform::PointerButton button = platform::PointerButton::Primary;
};

/// A window that automation can see.
struct WindowEntry {
    std::string name;
    platform::WindowId window;
    foundation::Rect bounds; ///< Its root's bounds from the last layout, DIPs.
};

/// In-process automation over the windows of an application (EPIC-014, ADR-0015, ADR-0016): their
/// semantic trees, actions on their widgets, and screenshots that leave out what must not be seen.
/// Borrows the windows, which must stay alive while added. UI thread only.
class AutomationService {
public:
    /// Where an action's input goes: the application's own path for input, so that its shortcuts
    /// run too. Empty: UiWindow::handleInput.
    using InputSink = std::function<void(const platform::RawInputEvent&)>;

    /// Actions on windows added without a sink of their own go to `sink`; with none, to each
    /// window's UiWindow::handleInput.
    explicit AutomationService(InputSink sink = {})
        : m_sink{std::move(sink)} {}

    AutomationService(const AutomationService&) = delete;
    AutomationService& operator=(const AutomationService&) = delete;
    AutomationService(AutomationService&&) = delete;
    AutomationService& operator=(AutomationService&&) = delete;
    ~AutomationService() = default;

    /// Makes `window` visible to automation as `name`, its input going to `sink`. Fails with
    /// InvalidArgument if the name is empty or taken.
    [[nodiscard]] Expected<void> addWindow(core::UiWindow& window, std::string name,
                                           InputSink sink = {});
    /// Takes `window` away; nothing if it was not added. Only compared, never used: it may be gone.
    void removeWindow(const core::UiWindow* window);

    /// The windows, in the order they were added.
    [[nodiscard]] std::vector<WindowEntry> windows() const;

    /// The semantic tree of window `window` (the first if empty), as of the last layout, each
    /// node's bounds being where its widget draws (its content bounds). Fails with NotFound for an
    /// unknown window.
    [[nodiscard]] Expected<core::AutomationNode> snapshot(std::string_view window = {}) const;

    /// The node with automation id `id` in window `window` (the first if empty). Fails with
    /// NotFound if there is none.
    [[nodiscard]] Expected<core::AutomationNode> find(std::string_view id,
                                                      std::string_view window = {}) const;

    /// Does `action` to the widget with id `id` in window `window` (the first if empty). Fails with
    /// NotFound for an unknown window or id, InvalidArgument if the widget is disabled or hidden,
    /// or if Focus, Type or Key is asked of a widget that cannot take the focus.
    [[nodiscard]] Expected<void> perform(std::string_view id, const Action& action,
                                         std::string_view window = {});

    /// The last frame of window `window` (the first if empty), at its pixel size, with every
    /// widget that is hidden from screenshots or sensitive covered by a plain box. Fails as
    /// UiWindow::captureFrame does, or with NotFound for an unknown window.
    [[nodiscard]] Expected<Image> screenshot(std::string_view window = {});

    /// The pointer that actions move, apart from every real one.
    static constexpr platform::PointerId kVirtualPointer{.value = 0x7A00'0000'0000'0001U};

    /// What the application lets agents run and read (ADR-0016): its commands with ids in
    /// `allowed`, and its properties. Replaces an earlier offer. Both must outlive the offer (see
    /// ScopedCommands).
    void offerCommands(core::CommandRouter& commands, core::PropertyStore& properties,
                       std::set<std::string, std::less<>> allowed);
    /// Takes the offer back.
    void withdrawCommands() noexcept;

    /// The offered commands and properties; null while nothing is offered.
    [[nodiscard]] core::CommandRouter* commands() const noexcept { return m_commands; }

    [[nodiscard]] core::PropertyStore* properties() const noexcept { return m_properties; }

    [[nodiscard]] const std::set<std::string, std::less<>>& allowedCommands() const noexcept {
        return m_allowed;
    }

private:
    struct Entry {
        std::string name;
        core::UiWindow* window = nullptr;
        InputSink sink;
    };

    [[nodiscard]] Expected<const Entry*> entryNamed(std::string_view name) const;
    /// Clicks of `button` at `at`, `clicks` counted as the platform would.
    static void click(const Entry& entry, Point at, platform::PointerButton button,
                      platform::KeyModifiers modifiers, std::uint32_t clicks);

    InputSink m_sink;
    std::vector<Entry> m_windows;
    core::CommandRouter* m_commands = nullptr;
    core::PropertyStore* m_properties = nullptr;
    std::set<std::string, std::less<>> m_allowed;
};

/// Offers an application's commands to automation while it lives (offerCommands at construction,
/// if there is a service; withdrawCommands at destruction).
class ScopedCommands {
public:
    /// Preconditions: `commands` and `properties` outlive this object.
    ScopedCommands(AutomationService* service, core::CommandRouter& commands,
                   core::PropertyStore& properties, std::set<std::string, std::less<>> allowed)
        : m_service{service} {
        if (m_service != nullptr) {
            m_service->offerCommands(commands, properties, std::move(allowed));
        }
    }

    ScopedCommands(const ScopedCommands&) = delete;
    ScopedCommands& operator=(const ScopedCommands&) = delete;
    ScopedCommands(ScopedCommands&&) = delete;
    ScopedCommands& operator=(ScopedCommands&&) = delete;

    ~ScopedCommands() {
        if (m_service != nullptr) {
            m_service->withdrawCommands();
        }
    }

private:
    AutomationService* m_service;
};

/// Shows a window to automation while it lives: adds it at construction, if there is a service,
/// and takes it away at destruction. A failure to add is ignored: the window simply stays unseen.
class ScopedWindow {
public:
    /// Precondition: `window` outlives this object.
    ScopedWindow(AutomationService* service, core::UiWindow& window, std::string name)
        : m_service{service}
        , m_window{&window} {
        if (m_service != nullptr && !m_service->addWindow(window, std::move(name)).has_value()) {
            m_service = nullptr;
        }
    }

    ScopedWindow(const ScopedWindow&) = delete;
    ScopedWindow& operator=(const ScopedWindow&) = delete;
    ScopedWindow(ScopedWindow&&) = delete;
    ScopedWindow& operator=(ScopedWindow&&) = delete;

    ~ScopedWindow() {
        if (m_service != nullptr) {
            m_service->removeWindow(m_window);
        }
    }

private:
    AutomationService* m_service;
    const core::UiWindow* m_window;
};

/// The node with id `id` in the tree `root`, or nullopt.
[[nodiscard]] std::optional<core::AutomationNode> findIn(const core::AutomationNode& root,
                                                         std::string_view id);

} // namespace coil::automation
