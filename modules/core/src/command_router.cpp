#include <coil/core/command_router.hpp>
#include <coil/core/property_store.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/value.hpp>
#include <coil/tasks/async_result.hpp>
#include <coil/tasks/ui_dispatcher.hpp>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::core {

using foundation::ErrorCode;
using foundation::Expected;
using foundation::Value;

CommandRouter::CommandRouter(const UiContext& context, tasks::UiDispatcher& ui,
                             PropertyStore& store)
    : m_context{&context}
    , m_ui{&ui}
    , m_store{&store}
    , m_self{std::make_shared<CommandRouter*>(this)} {}

CommandRouter::~CommandRouter() = default;

void CommandRouter::add(std::string id, CommandHandler handler, CommandPolicy policy) {
    COIL_EXPECTS(handler != nullptr);
    const bool added =
        m_entries
            .try_emplace(
                std::move(id),
                Entry{.handler = std::move(handler), .policy = policy, .runs = {}, .queue = {}})
            .second;
    COIL_EXPECTS(added);
}

Expected<void> CommandRouter::send(Command command, Done done, WidgetHandle source) {
    const auto found = m_entries.find(command.id);
    if (found == m_entries.end()) {
        return foundation::makeUnexpected(ErrorCode::NotFound,
                                          std::format("no command is called {}", command.id));
    }
    Entry& entry = found->second;
    Asked asked{.command = std::move(command), .done = std::move(done), .source = source};
    if (!entry.runs.empty()) {
        switch (entry.policy) {
        case CommandPolicy::IgnoreWhileRunning:
            return foundation::makeUnexpected(
                ErrorCode::Unavailable, std::format("{} is already running", asked.command.id));
        case CommandPolicy::Queue:
            entry.queue.push_back(std::move(asked));
            return {};
        case CommandPolicy::CancelPrevious:
            for (Run& run : std::exchange(entry.runs, {})) {
                tellCancelled(std::move(run.done), run.source);
            }
            break;
        case CommandPolicy::Allow:
            break;
        }
    }
    start(entry, std::move(asked));
    return {};
}

void CommandRouter::start(Entry& entry, Asked asked) {
    const std::uint64_t serial = m_nextSerial++;
    const std::string& id = asked.command.id;
    entry.runs.push_back(
        {.serial = serial, .done = std::move(asked.done), .source = asked.source, .work = {}});
    publish(id, "progress", {});
    publish(id, "running", Value{true});
    const CommandContext context{.reportProgress =
                                     [ui = m_ui, self = std::weak_ptr{m_self}, id = std::string{id},
                                      serial](double fraction) {
                                         ui->post(tasks::UiTask{[self, id, serial, fraction] {
                                             if (const auto router = self.lock()) {
                                                 (*router)->progress(id, serial, fraction);
                                             }
                                         }});
                                     },
                                 .source = asked.source};
    tasks::AsyncResult<void> work =
        entry.handler(asked.command, context)
            .then(*m_ui, [self = std::weak_ptr{m_self}, id = std::string{id},
                          serial](Expected<Value> outcome) {
                if (const auto router = self.lock()) {
                    (*router)->finish(id, serial, outcome);
                }
            });
    // Not there any more if the handler, or what is bound to the store, cancelled it.
    const auto run = std::ranges::find(entry.runs, serial, &Run::serial);
    if (run != entry.runs.end()) {
        run->work = std::move(work);
    }
}

void CommandRouter::finish(const std::string& id, std::uint64_t serial,
                           const Expected<Value>& outcome) {
    Entry& entry = m_entries.find(id)->second;
    const auto found = std::ranges::find(entry.runs, serial, &Run::serial);
    if (found == entry.runs.end()) {
        return;
    }
    const Run run = std::move(*found);
    entry.runs.erase(found);
    const bool failed = !outcome && outcome.error().code() != ErrorCode::Cancelled;
    publish(id, "lastError", failed ? Value{std::format("{}", outcome.error())} : Value{});
    if (entry.runs.empty() && !entry.queue.empty()) {
        Asked next = std::move(entry.queue.front());
        entry.queue.pop_front();
        start(entry, std::move(next));
    } else if (entry.runs.empty()) {
        publish(id, "progress", {});
        publish(id, "running", {});
    }
    tell(run.done, run.source, outcome);
}

void CommandRouter::progress(const std::string& id, std::uint64_t serial, double fraction) {
    const Entry& entry = m_entries.find(id)->second;
    if (std::ranges::contains(entry.runs, serial, &Run::serial)) {
        publish(id, "progress", Value{std::clamp(fraction, 0.0, 1.0)});
    }
}

void CommandRouter::cancel(std::string_view id) {
    const auto found = m_entries.find(id);
    if (found == m_entries.end()) {
        return;
    }
    Entry& entry = found->second;
    std::vector<Run> runs = std::exchange(entry.runs, {});
    for (Run& run : runs) {
        tellCancelled(std::move(run.done), run.source);
    }
    for (Asked& asked : std::exchange(entry.queue, {})) {
        tellCancelled(std::move(asked.done), asked.source);
    }
    if (!runs.empty()) {
        publish(found->first, "lastError", {});
        publish(found->first, "progress", {});
        publish(found->first, "running", {});
    }
}

std::vector<std::string> CommandRouter::commands() const {
    std::vector<std::string> ids;
    ids.reserve(m_entries.size());
    for (const auto& [id, entry] : m_entries) {
        ids.push_back(id);
    }
    return ids;
}

bool CommandRouter::isRunning(std::string_view id) const {
    const auto found = m_entries.find(id);
    return found != m_entries.end() && !found->second.runs.empty();
}

std::string CommandRouter::property(std::string_view id, std::string_view what) {
    return std::format("commands.{}.{}", id, what);
}

void CommandRouter::tellCancelled(Done done, WidgetHandle source) {
    if (!done) {
        return;
    }
    m_ui->post(tasks::UiTask{[self = std::weak_ptr{m_self}, done = std::move(done), source] {
        if (const auto router = self.lock()) {
            (*router)->tell(done, source, foundation::makeUnexpected(ErrorCode::Cancelled));
        }
    }});
}

void CommandRouter::tell(const Done& done, WidgetHandle source,
                         const Expected<Value>& outcome) const {
    if (done && (source.isNull() || m_context->resolve(source) != nullptr)) {
        done(outcome);
    }
}

void CommandRouter::publish(const std::string& id, std::string_view what, const Value& value) {
    m_store->set(property(id, what), value);
}

} // namespace coil::core
