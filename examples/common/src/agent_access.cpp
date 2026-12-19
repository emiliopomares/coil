#include <coil/automation/automation_service.hpp>
#include <coil/automation/virtual_input.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/image_spng/png.hpp>
#include <coil/mcp/mcp_server.hpp>
#include <coil/mcp_http/http_transport.hpp>
#include <coil/mcp_http/stdio_transport.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>

#include <agent_access/agent_access.hpp>

#include <charconv>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace agent_access {

coil::Expected<std::optional<Options>> fromArguments(std::span<char* const> arguments) {
    std::optional<Options> options;
    for (const char* argument : arguments) {
        const std::string_view given{argument};
        if (given == "--mcp") {
            Options set = options.value_or(Options{});
            set.http = true;
            options = set;
        } else if (given == "--mcp-stdio") {
            Options set = options.value_or(Options{});
            set.stdio = true;
            options = set;
        } else if (given.starts_with("--mcp-tier=")) {
            const std::string_view tier = given.substr(std::string_view{"--mcp-tier="}.size());
            Options set = options.value_or(Options{});
            if (tier == "observe") {
                set.tier = coil::mcp::Tier::Observe;
            } else if (tier == "interact") {
                set.tier = coil::mcp::Tier::Interact;
            } else if (tier == "command") {
                set.tier = coil::mcp::Tier::Command;
            } else {
                return coil::foundation::makeUnexpected(coil::ErrorCode::InvalidArgument,
                                                        std::format("no MCP tier \"{}\"", tier));
            }
            options = set;
        } else if (given.starts_with("--mcp-port=")) {
            const std::string_view digits = given.substr(std::string_view{"--mcp-port="}.size());
            std::uint16_t port = 0;
            const auto [end, error] =
                std::from_chars(digits.data(), digits.data() + digits.size(), port);
            if (error != std::errc{} || end != digits.data() + digits.size()) {
                return coil::foundation::makeUnexpected(coil::ErrorCode::InvalidArgument,
                                                        std::format("no port \"{}\"", digits));
            }
            Options set = options.value_or(Options{});
            set.port = port;
            set.http = true;
            options = set;
        }
    }
    if (options && !options->stdio) {
        options->http = true; // --mcp-tier alone.
    }
    return options;
}

bool takesStandardOutput(const std::optional<Options>& options) noexcept {
    return options && options->stdio;
}

AgentAccess::AgentAccess(const Options& options, std::string_view name,
                         coil::platform::WindowSystem& windows,
                         coil::platform::InputSource& realInput, std::ostream& log)
    : m_log{&log}
    , m_queue{[&windows] { windows.wake(); }}
    , m_input{realInput, [this] { m_queue.runPending(); }}
    , m_automation{[this](const coil::platform::RawInputEvent& event) { m_input.inject(event); }}
    , m_server{m_automation,
               coil::mcp::ServerOptions{
                   .name = std::string{name},
                   .version = "0.1.0",
                   .tier = options.tier,
                   .commands = {},
                   .encodePng =
                       [](const coil::Image& image) { return coil::image_spng::encodePng(image); },
                   .audit = [this](std::string_view line) { *m_log << line << '\n'; }}} {}

coil::Expected<std::unique_ptr<AgentAccess>>
AgentAccess::start(const Options& options, std::string_view name,
                   coil::platform::WindowSystem& windows, coil::platform::InputSource& realInput,
                   std::ostream& log) {
    auto access = std::make_unique<AgentAccess>(options, name, windows, realInput, log);
    AgentAccess* const self = access.get();
    const auto post = [self](std::function<void()> task) {
        self->m_queue.post(coil::tasks::UiTask{std::move(task)});
    };
    const auto handle = [self](const std::string& message) {
        return self->m_server.respond(message);
    };
    if (options.http) {
        auto transport = coil::mcp_http::HttpTransport::start(
            coil::mcp_http::HttpOptions{.port = options.port}, post, handle);
        if (!transport) {
            return std::unexpected{transport.error()};
        }
        access->m_http = std::move(*transport);
        const coil::mcp_http::HttpTransport& open = *access->m_http;
        log << std::format(
            "MCP: agents may connect to {} with the header \"Authorization: Bearer {}\"\n"
            "     Claude Code: claude mcp add --transport http {} {} --header "
            "\"Authorization: Bearer {}\"\n",
            open.url(), open.token(), name, open.url(), open.token());
    }
    if (options.stdio) {
        access->m_stdio =
            coil::mcp_http::StdioTransport::start(std::cin, std::cout, post, handle, [self] {
                *self->m_log << "MCP: standard input has ended; no more messages from the agent\n";
            });
        log << std::format("MCP: the agent that started {} talks to it over standard input and "
                           "output (--mcp-stdio)\n",
                           name);
    }
    return access;
}

AgentAccess::~AgentAccess() {
    // Before the queue and the server their messages reach.
    m_stdio.reset();
    m_http.reset();
}

} // namespace agent_access
