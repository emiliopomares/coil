#pragma once

#include <coil/foundation/error.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace coil::mcp_http {

struct HttpOptions {
    /// The port to listen on, on 127.0.0.1 only; 0 picks a free one.
    std::uint16_t port = 0;
    /// The bearer token every request must carry; empty makes a random one.
    std::string token;
    /// How long a request waits for the UI thread before it is answered 503.
    std::chrono::milliseconds timeout{30'000};
};

/// MCP's Streamable HTTP transport, the part this server needs (ADR-0016): POST /mcp with one
/// JSON-RPC message gets the answer as application/json, or 202 for a notification. Requests must
/// carry `Authorization: Bearer <token>` (401 otherwise), and an Origin header, if any, must be
/// that of this machine (403 otherwise), against DNS rebinding. GET /mcp is 405: the server sends
/// nothing of its own. Listens on its own thread; each message goes to `handle` on the UI thread,
/// through `post`.
class HttpTransport {
public:
    /// Runs a task on the UI thread, e.g. tasks::UiTaskQueue::post.
    using Post = std::function<void(std::function<void()>)>;
    /// One JSON-RPC message in, the answer out (empty for none), on the UI thread. Nullopt: no
    /// answer yet (e.g. a wait whose condition does not hold yet); the same message is handed in
    /// again about 50 ms later, until there is an answer or the request times out (503).
    using Handler = std::function<std::optional<std::string>(const std::string&)>;

    /// Starts listening. Fails with Unavailable if the port cannot be had.
    [[nodiscard]] static Expected<std::unique_ptr<HttpTransport>> start(HttpOptions options,
                                                                        Post post, Handler handle);

    HttpTransport(const HttpTransport&) = delete;
    HttpTransport& operator=(const HttpTransport&) = delete;
    HttpTransport(HttpTransport&&) = delete;
    HttpTransport& operator=(HttpTransport&&) = delete;
    /// Stops listening, gives up the requests still waiting for the UI thread, and joins its
    /// thread. Call it on the UI thread, before what `post` and `handle` use goes.
    ~HttpTransport();

    [[nodiscard]] std::uint16_t port() const noexcept;
    [[nodiscard]] const std::string& token() const noexcept;
    /// http://127.0.0.1:<port>/mcp
    [[nodiscard]] std::string url() const;

private:
    struct Impl;
    explicit HttpTransport(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> m_impl;
};

} // namespace coil::mcp_http
