#include <coil/foundation/error.hpp>
#include <coil/mcp_http/http_transport.hpp>

#include <httplib.h>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdint>
#include <format>
#include <future>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace coil::mcp_http {

namespace {

constexpr int kUnauthorized = 401;
constexpr int kForbidden = 403;
constexpr int kMethodNotAllowed = 405;
constexpr int kAccepted = 202;
constexpr int kUnavailable = 503;

/// 32 random hexadecimal digits.
std::string randomToken() {
    std::random_device device;
    std::string token;
    constexpr std::string_view kDigits = "0123456789abcdef";
    constexpr int kLength = 32;
    for (int index = 0; index < kLength; ++index) {
        token += kDigits.at(device() % kDigits.size());
    }
    return token;
}

/// Whether `origin` is that of this machine: http(s)://localhost or 127.0.0.1, any port.
bool isLocal(std::string_view origin) {
    for (const std::string_view scheme :
         {std::string_view{"http://"}, std::string_view{"https://"}}) {
        if (origin.starts_with(scheme)) {
            const std::string_view host = origin.substr(scheme.size());
            for (const std::string_view local :
                 {std::string_view{"localhost"}, std::string_view{"127.0.0.1"}}) {
                if (host == local || host.starts_with(std::string{local} + ":")) {
                    return true;
                }
            }
        }
    }
    return false;
}

} // namespace

struct HttpTransport::Impl {
    HttpOptions options;
    Post post;
    Handler handle;
    httplib::Server server;
    std::thread thread;
    int port = 0;
    /// Shared with the tasks posted, which may outlive the transport in the UI queue.
    std::shared_ptr<std::atomic<bool>> stopping = std::make_shared<std::atomic<bool>>(false);

    void serve(const httplib::Request& request, httplib::Response& response) const {
        if (request.get_header_value("Authorization") != "Bearer " + options.token) {
            response.status = kUnauthorized;
            return;
        }
        if (request.has_header("Origin") && !isLocal(request.get_header_value("Origin"))) {
            response.status = kForbidden;
            return;
        }
        // Handed to the UI thread until it answers: a handler that cannot answer yet (nullopt) is
        // asked again kRetry later, until the request times out.
        constexpr auto kPoll = std::chrono::milliseconds{50};
        constexpr auto kRetry = std::chrono::milliseconds{50};
        const auto deadline = std::chrono::steady_clock::now() + options.timeout;
        std::optional<std::string> answered;
        while (!answered) {
            const auto answer = std::make_shared<std::promise<std::optional<std::string>>>();
            std::future<std::optional<std::string>> future = answer->get_future();
            post([answer, body = request.body, handler = handle, stop = stopping] {
                answer->set_value(stop->load() ? std::optional<std::string>{std::string{}}
                                               : handler(body));
            });
            while (future.wait_for(kPoll) != std::future_status::ready) {
                if (stopping->load() || std::chrono::steady_clock::now() >= deadline) {
                    response.status = kUnavailable;
                    return;
                }
            }
            answered = future.get();
            if (!answered) {
                if (stopping->load() || std::chrono::steady_clock::now() + kRetry >= deadline) {
                    response.status = kUnavailable;
                    return;
                }
                std::this_thread::sleep_for(kRetry);
            }
        }
        std::string body = std::move(*answered);
        if (body.empty()) {
            response.status = kAccepted;
            return;
        }
        response.set_content(std::move(body), "application/json");
    }
};

HttpTransport::HttpTransport(std::unique_ptr<Impl> impl)
    : m_impl{std::move(impl)} {}

Expected<std::unique_ptr<HttpTransport>> HttpTransport::start(HttpOptions options, Post post,
                                                              Handler handle) {
    auto impl = std::make_unique<Impl>();
    if (options.token.empty()) {
        options.token = randomToken();
    }
    impl->options = std::move(options);
    impl->post = std::move(post);
    impl->handle = std::move(handle);
    // Not httplib's default SO_REUSEPORT, which lets another process listen on the same port and
    // take the agent's requests, token and all.
    impl->server.set_socket_options([](socket_t socket) {
#ifdef _WIN32
        static_cast<void>(httplib::set_socket_opt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1));
#else
        static_cast<void>(httplib::set_socket_opt(socket, SOL_SOCKET, SO_REUSEADDR, 1));
#endif
    });
    Impl* const self = impl.get();
    impl->server.Post("/mcp", [self](const httplib::Request& request, httplib::Response& response) {
        self->serve(request, response);
    });
    impl->server.Get("/mcp", [](const httplib::Request&, httplib::Response& response) {
        response.status = kMethodNotAllowed;
    });
    constexpr std::string_view kLoopback = "127.0.0.1";
    if (impl->options.port == 0) {
        impl->port = impl->server.bind_to_any_port(std::string{kLoopback});
    } else {
        impl->port = impl->server.bind_to_port(std::string{kLoopback}, impl->options.port)
                         ? impl->options.port
                         : -1;
    }
    if (impl->port <= 0) {
        return foundation::makeUnexpected(
            ErrorCode::Unavailable,
            std::format("cannot listen on {}:{}", kLoopback, impl->options.port));
    }
    impl->thread = std::thread{[self] { self->server.listen_after_bind(); }};
    return std::unique_ptr<HttpTransport>{new HttpTransport{std::move(impl)}};
}

HttpTransport::~HttpTransport() {
    m_impl->stopping->store(true);
    m_impl->server.stop();
    if (m_impl->thread.joinable()) {
        m_impl->thread.join();
    }
}

std::uint16_t HttpTransport::port() const noexcept {
    return static_cast<std::uint16_t>(m_impl->port);
}

const std::string& HttpTransport::token() const noexcept {
    return m_impl->options.token;
}

std::string HttpTransport::url() const {
    return std::format("http://127.0.0.1:{}/mcp", m_impl->port);
}

} // namespace coil::mcp_http
