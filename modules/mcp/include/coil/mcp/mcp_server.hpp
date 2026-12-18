#pragma once

#include <coil/automation/automation_service.hpp>
#include <coil/core/command_router.hpp>
#include <coil/core/property_store.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/foundation/value.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace coil::mcp {

/// The MCP revision this server speaks; it answers `initialize` with it whatever the client asks.
inline constexpr std::string_view kProtocolVersion = "2025-06-18";

/// What an agent may do (ADR-0016). Each tier includes the ones before it.
enum class Tier : std::uint8_t {
    Observe,  ///< Read the semantic tree, the properties and the commands; take screenshots.
    Interact, ///< Also act on widgets as a user would (click, type, press keys, scroll, drag).
    Command,  ///< Also run the commands it is allowed and set properties.
};

struct ServerOptions {
    std::string name = "coil";
    std::string version = "0.1.0";
    Tier tier = Tier::Observe;
    /// The commands an agent may list and run at the Command tier; none by default.
    std::set<std::string, std::less<>> commands;
    /// Writes a screenshot as PNG; without it, ui_screenshot is not offered.
    std::function<Expected<std::vector<std::byte>>(const Image&)> encodePng;
    /// Told of every tool call and how it went, in one line (the audit log).
    std::function<void(std::string_view)> audit;
};

/// The Model Context Protocol over one application (ADR-0016): JSON-RPC 2.0 messages in, answers
/// out, with the tools of `tools()` acting through `automation`, `commands` and `properties`
/// (either may be null, and its tools are then not offered). No transport: a backend reads the
/// messages and hands them here on the UI thread. Borrows everything it is given. UI thread only.
class McpServer {
public:
    McpServer(automation::AutomationService& automation, ServerOptions options,
              core::CommandRouter* commands = nullptr, core::PropertyStore* properties = nullptr);

    /// The answer to the JSON-RPC message `message`, as JSON text; empty for a notification, which
    /// gets none. Malformed messages get JSON-RPC errors, and failed tool calls results that say so
    /// (`isError`), as MCP asks.
    [[nodiscard]] std::string handle(std::string_view message);

    /// The names of the tools offered at the server's tier.
    [[nodiscard]] std::vector<std::string> tools() const;

private:
    struct Tool {
        std::string name;
        std::string description;
        foundation::Value inputSchema;
        Tier tier = Tier::Observe;
        std::function<Expected<foundation::Value>(const foundation::Value&)> run;
    };

    void addTools();
    void addCommandTools();
    [[nodiscard]] foundation::Value answer(std::string_view method, const foundation::Value& params,
                                           bool& failed);
    [[nodiscard]] foundation::Value callTool(const foundation::Value& params);
    [[nodiscard]] Expected<foundation::Value> screenshot(const foundation::Value& arguments);
    [[nodiscard]] Expected<foundation::Value> perform(const foundation::Value& arguments);

    automation::AutomationService* m_automation;
    ServerOptions m_options;
    core::CommandRouter* m_commands;
    core::PropertyStore* m_properties;
    std::vector<Tool> m_tools;
};

/// A node of the semantic tree as JSON-ready data, its children down to `depth` levels (all if
/// negative). Flags that are false are left out.
[[nodiscard]] foundation::Value toValue(const core::AutomationNode& node, int depth = -1);

/// The key called `name` ("Enter", "Escape", "Tab", "Space", "A", "Digit1", "F5", "Left", ...).
[[nodiscard]] Expected<platform::Key> keyNamed(std::string_view name);

/// `bytes` in base64, as MCP carries images.
[[nodiscard]] std::string base64(const std::vector<std::byte>& bytes);

} // namespace coil::mcp
