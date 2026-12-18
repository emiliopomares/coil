#pragma once

#include <coil/automation/automation_service.hpp>
#include <coil/automation/virtual_input.hpp>
#include <coil/foundation/error.hpp>
#include <coil/mcp/mcp_server.hpp>
#include <coil/mcp_http/http_transport.hpp>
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
};

/// The options the command line asks for: `--mcp` turns agent access on; `--mcp-tier=observe`,
/// `interact` (the default) or `command`, and `--mcp-port=<n>`, refine it. nullopt without
/// `--mcp`, which keeps it off (ADR-0016). Fails with InvalidArgument for a value it does not know.
[[nodiscard]] coil::Expected<std::optional<Options>>
fromArguments(std::span<char* const> arguments);

/// An example's door for coding agents (ADR-0016): an MCP server over its windows on loopback,
/// with a token, acting through a virtual input device that the example reads as its input. Give
/// the example input() in place of the real source and automation() to add its windows to. It
/// writes how to connect, and every tool call, to `log`. UI thread only.
class AgentAccess {
public:
    /// Listens on 127.0.0.1. Fails as HttpTransport::start does.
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

    [[nodiscard]] const coil::mcp_http::HttpTransport& transport() const noexcept {
        return *m_transport;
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
    std::unique_ptr<coil::mcp_http::HttpTransport> m_transport; ///< Goes first.
};

} // namespace agent_access
