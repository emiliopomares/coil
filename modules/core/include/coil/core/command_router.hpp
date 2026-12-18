#pragma once

#include <coil/core/property_store.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/value.hpp>
#include <coil/tasks/async_result.hpp>
#include <coil/tasks/ui_dispatcher.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace coil::core {

/// Something the user asked for, e.g. {"scene.save", {path: ...}} (ADR-0008).
struct Command {
    std::string id;
    foundation::Value args;
};

/// What a handler gets besides the command.
struct CommandContext {
    /// Tells how far the command is, 0 to 1. May be copied, and called from any thread; does
    /// nothing once the command is over. Callable as long as the router's UiDispatcher exists.
    std::function<void(double)> reportProgress;
    WidgetHandle source; ///< The widget that asked for it, which may be gone; or null.
};

/// Starts a command, on the UI thread, and returns at once: slow work goes on elsewhere (see
/// tasks::runOn). Cancelling the command cancels the result.
using CommandHandler =
    std::function<tasks::AsyncResult<foundation::Value>(const Command&, const CommandContext&)>;

/// What happens to a command while another with its id is running (ADR-0014).
enum class CommandPolicy : std::uint8_t {
    IgnoreWhileRunning, ///< It is refused.
    CancelPrevious,     ///< It takes the place of the other.
    Queue,              ///< It starts when the other is over.
    Allow,              ///< Both run.
};

/// Hands commands to the handlers registered for them, and keeps how they are doing in a
/// PropertyStore, where buttons, progress bars and messages can be bound to it (ADR-0014):
/// - commands.<id>.running: true while any is; else null.
/// - commands.<id>.progress: the last reported, 0 to 1; null if none is known.
/// - commands.<id>.lastError: the text of the error of the last one to end; null if it succeeded or
///   was cancelled.
/// UI thread only.
class CommandRouter {
public:
    /// What a command came to.
    using Done = std::function<void(const foundation::Expected<foundation::Value>&)>;

    /// Borrows everything, which must outlive it.
    CommandRouter(const UiContext& context, tasks::UiDispatcher& ui, PropertyStore& store);

    CommandRouter(const CommandRouter&) = delete;
    CommandRouter& operator=(const CommandRouter&) = delete;
    CommandRouter(CommandRouter&&) = delete;
    CommandRouter& operator=(CommandRouter&&) = delete;
    /// Cancels what is running; nobody is told.
    ~CommandRouter();

    /// From now on `handler` runs the commands called `id`. Precondition: none does yet.
    void add(std::string id, CommandHandler handler,
             CommandPolicy policy = CommandPolicy::IgnoreWhileRunning);

    /// Starts `command`, or queues it. `done` (if any) is told the outcome later, never before this
    /// returns, unless `source` is given and is gone by then. Fails, without calling `done`, with
    /// NotFound if nothing handles it and Unavailable if it is refused because one is running.
    [[nodiscard]] foundation::Expected<void> send(Command command, Done done = {},
                                                  WidgetHandle source = {});

    /// Cancels the commands called `id` that are running or queued: they end with Cancelled.
    void cancel(std::string_view id);

    /// The ids of the commands added, in order of their ids.
    [[nodiscard]] std::vector<std::string> commands() const;

    /// Whether a command called `id` is running.
    [[nodiscard]] bool isRunning(std::string_view id) const;

    /// The path of `what` ("running", "progress" or "lastError") of the commands called `id`.
    [[nodiscard]] static std::string property(std::string_view id, std::string_view what);

private:
    struct Asked {
        Command command;
        Done done;
        WidgetHandle source;
    };

    struct Run {
        std::uint64_t serial = 0;
        Done done;
        WidgetHandle source;
        std::optional<tasks::AsyncResult<void>> work; ///< Dropping it cancels.
    };

    struct Entry {
        CommandHandler handler;
        CommandPolicy policy = CommandPolicy::IgnoreWhileRunning;
        std::vector<Run> runs;
        std::deque<Asked> queue;
    };

    void start(Entry& entry, Asked asked);
    void finish(const std::string& id, std::uint64_t serial,
                const foundation::Expected<foundation::Value>& outcome);
    void progress(const std::string& id, std::uint64_t serial, double fraction);
    /// Tells `done`, from the dispatcher, that its command was cancelled.
    void tellCancelled(Done done, WidgetHandle source);
    void tell(const Done& done, WidgetHandle source,
              const foundation::Expected<foundation::Value>& outcome) const;
    void publish(const std::string& id, std::string_view what, const foundation::Value& value);

    const UiContext* m_context;
    tasks::UiDispatcher* m_ui;
    PropertyStore* m_store;
    std::map<std::string, Entry, std::less<>> m_entries;
    std::uint64_t m_nextSerial = 1;
    /// What tasks on the dispatcher hold weakly, since they may run after the router is gone.
    std::shared_ptr<CommandRouter*> m_self;
};

} // namespace coil::core
