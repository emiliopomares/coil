#include <coil/mcp_http/stdio_transport.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <istream>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <string>
#include <thread>
#include <utility>

namespace coil::mcp_http {

/// Shared by the transport, its reading thread and the tasks it posts, which may outlive it.
struct StdioTransport::State {
    std::istream* in = nullptr;
    std::ostream* out = nullptr;
    Post post;
    Handler handle;
    std::function<void()> closed;
    std::thread thread;
    /// Guards posting and writing against stopping, and `reading`.
    std::mutex mutex;
    /// Set once, on the UI thread; read there by the posted tasks and under `mutex` here.
    std::atomic<bool> stopping{false};
    bool reading = false;

    static std::optional<std::string> answerOf(const std::shared_ptr<State>& state,
                                               const std::string& message);
    static bool nextMessage(const std::shared_ptr<State>& state, std::string& message);
    static void readAll(const std::shared_ptr<State>& state);
};

/// The UI thread's answer to `message`, asked again while it has none yet; nullopt once stopped.
std::optional<std::string> StdioTransport::State::answerOf(const std::shared_ptr<State>& state,
                                                           const std::string& message) {
    constexpr auto kPoll = std::chrono::milliseconds{50};
    constexpr auto kRetry = std::chrono::milliseconds{50};
    while (true) {
        const auto answer = std::make_shared<std::promise<std::optional<std::string>>>();
        std::future<std::optional<std::string>> future = answer->get_future();
        {
            const std::scoped_lock lock{state->mutex};
            if (state->stopping.load()) {
                return std::nullopt;
            }
            // Shared, not copied: the task is copied as it is posted.
            state->post([answer, state, text = std::make_shared<const std::string>(message)] {
                answer->set_value(state->stopping.load() ? std::nullopt : state->handle(*text));
            });
        }
        while (future.wait_for(kPoll) != std::future_status::ready) {
            if (state->stopping.load()) {
                return std::nullopt;
            }
        }
        if (std::optional<std::string> answered = future.get()) {
            return answered;
        }
        if (state->stopping.load()) {
            return std::nullopt;
        }
        std::this_thread::sleep_for(kRetry);
    }
}

/// The next message on the input: false at its end, or once stopped (`message` is then unset).
bool StdioTransport::State::nextMessage(const std::shared_ptr<State>& state, std::string& message) {
    while (true) {
        {
            const std::scoped_lock lock{state->mutex};
            if (state->stopping.load()) {
                return false;
            }
            state->reading = true;
        }
        const bool read = static_cast<bool>(std::getline(*state->in, message));
        const std::scoped_lock lock{state->mutex};
        state->reading = false;
        if (state->stopping.load()) {
            return false;
        }
        if (!read) {
            state->post([state] {
                if (!state->stopping.load() && state->closed) {
                    state->closed();
                }
            });
            return false;
        }
        if (message.ends_with('\r')) {
            message.pop_back();
        }
        if (!message.empty()) {
            return true;
        }
    }
}

void StdioTransport::State::readAll(const std::shared_ptr<State>& state) {
    std::string message;
    while (nextMessage(state, message)) {
        const std::optional<std::string> answer = answerOf(state, message);
        if (!answer) {
            return;
        }
        if (answer->empty()) {
            continue;
        }
        const std::scoped_lock lock{state->mutex};
        if (state->stopping.load()) {
            return;
        }
        *state->out << *answer << '\n' << std::flush;
    }
}

StdioTransport::StdioTransport(std::shared_ptr<State> state)
    : m_state{std::move(state)} {}

std::unique_ptr<StdioTransport> StdioTransport::start(std::istream& in, std::ostream& out,
                                                      Post post, Handler handle,
                                                      std::function<void()> closed) {
    auto state = std::make_shared<State>();
    state->in = &in;
    state->out = &out;
    state->post = std::move(post);
    state->handle = std::move(handle);
    state->closed = std::move(closed);
    state->thread = std::thread{[state] { State::readAll(state); }};
    return std::unique_ptr<StdioTransport>{new StdioTransport{std::move(state)}};
}

StdioTransport::~StdioTransport() {
    bool reading = false;
    {
        const std::scoped_lock lock{m_state->mutex};
        m_state->stopping.store(true);
        reading = m_state->reading;
    }
    // Not reading: the thread sees `stopping` within a poll and ends, so it can be joined. Reading:
    // only the input's end ends the read, so the thread is left to end then; it holds the state.
    if (reading) {
        m_state->thread.detach();
    } else if (m_state->thread.joinable()) {
        m_state->thread.join();
    }
}

} // namespace coil::mcp_http
