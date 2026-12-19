#pragma once

#include <coil/automation/automation_service.hpp>
#include <coil/core/command_router.hpp>
#include <coil/core/property_store.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/foundation/value.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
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
    /// The time, for how long ui_wait_for has waited; empty: std::chrono::steady_clock.
    std::function<std::chrono::steady_clock::time_point()> now;
};

/// The Model Context Protocol over one application (ADR-0016): JSON-RPC 2.0 messages in, answers
/// out, with the tools of `tools()` acting through `automation`, `commands` and `properties`.
/// Either may be null: then those that the application offers to `automation` are used, with the
/// commands it allows there (AutomationService::offerCommands), and while there are none, their
/// tools are not offered. No transport: a backend reads the
/// messages and hands them here on the UI thread. Borrows everything it is given. UI thread only.
class McpServer {
public:
    McpServer(automation::AutomationService& automation, ServerOptions options,
              core::CommandRouter* commands = nullptr, core::PropertyStore* properties = nullptr);

    /// The answer to the JSON-RPC message `message`, as JSON text; empty for a notification, which
    /// gets none. Malformed messages get JSON-RPC errors, and failed tool calls results that say so
    /// (`isError`), as MCP asks.
    [[nodiscard]] std::string handle(std::string_view message);

    /// As handle, except for a ui_wait_for whose condition does not hold yet and whose time is not
    /// up: nullopt, for the transport to hand in the same message again shortly. Its time counts
    /// from when the message first came.
    [[nodiscard]] std::optional<std::string> respond(std::string_view message);

    /// The names of the tools offered at the server's tier.
    [[nodiscard]] std::vector<std::string> tools() const;

private:
    struct Tool {
        std::string name;
        std::string description;
        foundation::Value inputSchema;
        Tier tier = Tier::Observe;
        std::function<Expected<foundation::Value>(const foundation::Value&)> run;
        /// Whether it is offered now; empty: always.
        std::function<bool()> available;
    };

    void addTools();
    void addCommandTools();
    [[nodiscard]] foundation::Value answer(std::string_view method, const foundation::Value& params,
                                           bool& failed);
    [[nodiscard]] foundation::Value callTool(const foundation::Value& params);
    [[nodiscard]] Expected<foundation::Value> screenshot(const foundation::Value& arguments);
    [[nodiscard]] Expected<foundation::Value> perform(const foundation::Value& arguments);
    [[nodiscard]] Expected<foundation::Value> waitFor(const foundation::Value& arguments);
    /// handle and respond: `mayWait` says whether a wait may answer "not yet".
    [[nodiscard]] std::optional<std::string> answerMessage(std::string_view message, bool mayWait);
    [[nodiscard]] std::chrono::steady_clock::time_point now() const;
    /// Whether `tool` is offered now: at the server's tier, and available.
    [[nodiscard]] bool offers(const Tool& tool) const;
    /// The commands and properties given at construction, else those offered to automation.
    [[nodiscard]] core::CommandRouter* router() const;
    [[nodiscard]] core::PropertyStore* store() const;
    /// Whether agents may run the command `id`.
    [[nodiscard]] bool isAllowed(std::string_view id) const;

    automation::AutomationService* m_automation;
    ServerOptions m_options;
    core::CommandRouter* m_commands;
    core::PropertyStore* m_properties;
    std::vector<Tool> m_tools;
    /// When each wait still going first came, by its message.
    std::map<std::string, std::chrono::steady_clock::time_point, std::less<>> m_waits;
    /// The message being answered, whether it may wait, how long it has, and whether it waits on.
    std::string m_message;
    bool m_mayWait = false;
    std::chrono::milliseconds m_waited{0};
    bool m_pending = false;
};

/// A node of the semantic tree as JSON-ready data, its children down to `depth` levels (all if
/// negative). Flags that are false are left out.
[[nodiscard]] foundation::Value toValue(const core::AutomationNode& node, int depth = -1);

/// The key called `name` ("Enter", "Escape", "Tab", "Space", "A", "Digit1", "F5", "Left", ...).
[[nodiscard]] Expected<platform::Key> keyNamed(std::string_view name);

/// `bytes` in base64, as MCP carries images.
[[nodiscard]] std::string base64(const std::vector<std::byte>& bytes);

} // namespace coil::mcp
