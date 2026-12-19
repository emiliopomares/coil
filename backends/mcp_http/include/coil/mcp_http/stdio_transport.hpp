#pragma once

#include <functional>
#include <istream>
#include <memory>
#include <optional>
#include <ostream>
#include <string>

namespace coil::mcp_http {

/// MCP's stdio transport (ADR-0016 Amendment 2), for agent hosts that start the application
/// themselves: one JSON-RPC message per line on `in`, each answer on a line of its own on `out`,
/// nothing for a notification. Only the process that started the application holds the pipes, so
/// there is no token. Reads on its own thread and hands each message to `handle` on the UI thread,
/// through `post`, one at a time, in order. A handler with no answer yet (nullopt) is asked again
/// about 50 ms later, until it answers. At the end of `in` it posts `closed`, once.
/// Nothing else may write to `out` while it runs: answers are all the agent may read there.
class StdioTransport {
public:
    /// Runs a task on the UI thread, e.g. tasks::UiTaskQueue::post.
    using Post = std::function<void(std::function<void()>)>;
    /// One JSON-RPC message in, the answer out (empty for none); nullopt for no answer yet.
    using Handler = std::function<std::optional<std::string>(const std::string&)>;

    /// Starts reading. `in` and `out` must outlive the reading, which a read blocked in `in` may
    /// make last past the transport (see the destructor): std::cin and std::cout do.
    [[nodiscard]] static std::unique_ptr<StdioTransport> start(std::istream& in, std::ostream& out,
                                                               Post post, Handler handle,
                                                               std::function<void()> closed);

    StdioTransport(const StdioTransport&) = delete;
    StdioTransport& operator=(const StdioTransport&) = delete;
    StdioTransport(StdioTransport&&) = delete;
    StdioTransport& operator=(StdioTransport&&) = delete;
    /// Stops: from now on nothing is posted, handled or written. Joins the reading thread unless it
    /// is blocked reading `in`, which no portable call can end; that thread is left to end with
    /// the input, touching nothing but `in`. Call it on the UI thread, before what `post` and
    /// `handle` use goes.
    ~StdioTransport();

private:
    struct State;
    explicit StdioTransport(std::shared_ptr<State> state);

    std::shared_ptr<State> m_state;
};

} // namespace coil::mcp_http
