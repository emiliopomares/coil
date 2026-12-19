#pragma once

#include <coil/automation/automation_service.hpp>
#include <coil/automation/virtual_input.hpp>
#include <coil/foundation/error.hpp>
#include <coil/mcp/mcp_server.hpp>
#include <coil/mcp_http/http_transport.hpp>
#include <coil/mcp_http/stdio_transport.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/tasks/ui_task_queue.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string_view>

namespace agent_access {

struct Options {
    coil::mcp::Tier tier = coil::mcp::Tier::Interact;
    std::uint16_t port = 0; ///< 0: any free one.
    bool http = false;      ///< Listen on 127.0.0.1, with a token.
    bool stdio = false;     ///< Talk over standard input and output.
};

/// The options the command line asks for: `--mcp` turns agent access on over HTTP, `--mcp-stdio`
/// over standard input and output (for an agent host that starts the example), and both give
/// both. `--mcp-tier=observe`, `interact` (the default) or `command` refines it, and
/// `--mcp-port=<n>` asks for HTTP on that port; either alone means `--mcp`. nullopt without any,
/// which keeps it off (ADR-0016). Fails with InvalidArgument for a value it does not know.
[[nodiscard]] coil::Expected<std::optional<Options>>
fromArguments(std::span<char* const> arguments);

/// Whether standard output is the agent's (`--mcp-stdio`): the example must then log elsewhere.
[[nodiscard]] bool takesStandardOutput(const std::optional<Options>& options) noexcept;

/// An example's door for coding agents (ADR-0016): an MCP server over its windows, on loopback
/// with a token and/or over standard input and output, acting through a virtual input device that
/// the example reads as its input. Give the example input() in place of the real source and
/// automation() to add its windows to. It writes how to connect, and every tool call, to `log`. UI
/// thread only.
class AgentAccess {
public:
    /// Listens on 127.0.0.1 and/or reads standard input, as `options` ask. Fails as
    /// HttpTransport::start does.
    [[nodiscard]] static coil::Expected<std::unique_ptr<AgentAccess>>
    start(const Options& options, std::string_view name, coil::platform::WindowSystem& windows,
          coil::platform::InputSource& realInput, std::ostream& log);

    AgentAccess(const AgentAccess&) = delete;
    AgentAccess& operator=(const AgentAccess&) = delete;
    AgentAccess(AgentAccess&&) = delete;
    AgentAccess& operator=(AgentAccess&&) = delete;
    ~AgentAccess();

    [[nodiscard]] coil::platform::InputSource& input() noexcept { return m_input; }

    [[nodiscard]] coil::automation::AutomationService& automation() noexcept {
        return m_automation;
    }

    /// The HTTP transport, if `--mcp` asked for one.
    [[nodiscard]] const coil::mcp_http::HttpTransport* http() const noexcept {
        return m_http.get();
    }

    /// For start() only.
    AgentAccess(const Options& options, std::string_view name,
                coil::platform::WindowSystem& windows, coil::platform::InputSource& realInput,
                std::ostream& log);

private:
    std::ostream* m_log;
    coil::tasks::UiTaskQueue m_queue;
    coil::automation::VirtualInput m_input;
    coil::automation::AutomationService m_automation;
    coil::mcp::McpServer m_server;
    std::unique_ptr<coil::mcp_http::HttpTransport> m_http;   ///< Goes first.
    std::unique_ptr<coil::mcp_http::StdioTransport> m_stdio; ///< Goes first.
};

} // namespace agent_access
