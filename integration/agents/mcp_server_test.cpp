// McpServer: JSON-RPC in, MCP answers out, tools at the tier the application allows.
#include <coil/automation/automation_service.hpp>
#include <coil/core/command_router.hpp>
#include <coil/core/property_store.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/testing/recording_widget.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/foundation/value.hpp>
#include <coil/json/json.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/mcp/mcp_server.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/tasks/async_result.hpp>
#include <coil/tasks/testing/manual_ui_dispatcher.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using coil::foundation::Expected;
using coil::foundation::Value;
using coil::mcp::McpServer;
using coil::mcp::ServerOptions;
using coil::mcp::Tier;
using Map = Value::Map;

/// An application with one 200 x 100 window holding a button-like "ok", a "bake" command, and an
/// MCP server over them at `tier`.
struct App {
    explicit App(Tier tier) {
        context.setFrameScheduler(&scheduler);
        window = windows.createWindow({.title = "w", .size = {.width = 200, .height = 100}})
                     .value_or(coil::platform::WindowId{});
        auto root = std::make_unique<coil::core::testing::RecordingWidget>(context, "root", log);
        ok = &coil::core::testing::addRecordingChild(
            *root, "ok", log,
            coil::layout::ModifierChain{}
                .then(coil::layout::align(coil::layout::Alignment::topStart()))
                .then(coil::layout::size({.width = 40.0F, .height = 20.0F})));
        EXPECT_TRUE(root->setAutomationId("root").has_value());
        EXPECT_TRUE(ok->setAutomationId("ok").has_value());
        ok->setDefaultReply(coil::core::Reply::handled());
        ui = coil::core::UiWindow::create(context, windows, renderer, window, std::move(root))
                 .value_or(nullptr);
        EXPECT_NE(ui, nullptr);
        if (ui) {
            EXPECT_TRUE(ui->renderFrame().has_value());
            EXPECT_TRUE(automation.addWindow(*ui, "main").has_value());
        }
        router.add("bake", [this](const coil::core::Command& command,
                                  const coil::core::CommandContext& /*call*/) {
            baked.push_back(command.args);
            return coil::tasks::AsyncResult<Value>::ready(Value{"done"});
        });
        router.add("burn", [](const coil::core::Command&, const coil::core::CommandContext&) {
            return coil::tasks::AsyncResult<Value>::ready(Value{});
        });
        server = std::make_unique<McpServer>(
            automation,
            ServerOptions{.tier = tier,
                          .commands = {"bake"},
                          .encodePng = [](const coil::Image&) -> Expected<std::vector<std::byte>> {
                              return std::vector<std::byte>{std::byte{1}, std::byte{2},
                                                            std::byte{3}};
                          },
                          .audit = [this](std::string_view line) { audited.emplace_back(line); },
                          .now = [this] { return now; }},
            &router, &store);
    }

    /// The answer to a request of `method` with `params`, parsed.
    [[nodiscard]] Value ask(std::string_view method, const Value& params = Value{Map{}}) const {
        const std::string request =
            coil::json::serialize(Value{Map{{"jsonrpc", Value{"2.0"}},
                                            {"id", Value{7}},
                                            {"method", Value{std::string{method}}},
                                            {"params", params}}});
        return coil::json::parse(server->handle(request)).value_or(Value{});
    }

    /// A tools/call request of tool `name` with `arguments`, as JSON text.
    [[nodiscard]] static std::string callRequest(std::string_view name, Map arguments) {
        return coil::json::serialize(
            Value{Map{{"jsonrpc", Value{"2.0"}},
                      {"id", Value{8}},
                      {"method", Value{"tools/call"}},
                      {"params", Value{Map{{"name", Value{std::string{name}}},
                                           {"arguments", Value{std::move(arguments)}}}}}}});
    }

    /// The result of calling tool `name` with `arguments`.
    [[nodiscard]] Value call(std::string_view name, Map arguments = {}) const {
        return ask("tools/call", Value{Map{{"name", Value{std::string{name}}},
                                           {"arguments", Value{std::move(arguments)}}}})
            .at("result");
    }

    [[nodiscard]] std::vector<std::string> listed() const {
        std::vector<std::string> names;
        const Value answer = ask("tools/list"); // Kept: what follows points into it.
        if (const auto* tools = answer.at("result").at("tools").as<Value::Array>()) {
            for (const Value& tool : *tools) {
                names.push_back(tool.at("name").valueOr(std::string{}));
            }
        }
        return names;
    }

    coil::platform::testing::FakeClock clock;
    coil::platform::testing::FakeWindowSystem windows{clock};
    coil::render::testing::RecordingRenderBackend renderer;
    coil::platform::FrameScheduler scheduler{clock, std::chrono::milliseconds{16}};
    coil::core::UiContext context;
    coil::core::testing::DeliveryLog log;
    coil::platform::WindowId window;
    coil::core::testing::RecordingWidget* ok = nullptr;
    std::unique_ptr<coil::core::UiWindow> ui;
    coil::automation::AutomationService automation;
    coil::tasks::testing::ManualUiDispatcher dispatcher;
    coil::core::PropertyStore store;
    coil::core::CommandRouter router{context, dispatcher, store};
    std::vector<Value> baked;
    std::vector<std::string> audited;
    std::chrono::steady_clock::time_point now; ///< What the server takes for the time.
    std::unique_ptr<McpServer> server;
};

bool isError(const Value& result) {
    return result.at("isError").valueOr(false);
}

TEST(McpServer, IntroducesItselfAndAnswersNoNotification) {
    const App app{Tier::Observe};
    const Value answer =
        app.ask("initialize", Value{Map{{"protocolVersion", Value{"2025-03-26"}}}});
    EXPECT_EQ(answer.at("id"), Value{7});
    EXPECT_EQ(answer.at("result").at("protocolVersion"), Value{"2025-06-18"});
    EXPECT_EQ(answer.at("result").at("serverInfo").at("name"), Value{"coil"});
    EXPECT_FALSE(answer.at("result").at("capabilities").at("tools").isNull());
    EXPECT_EQ(app.server->handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"), "");
    // What the transports ask: an empty answer, not "no answer yet", which they would ask again.
    EXPECT_EQ(app.server->respond(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"),
              std::optional<std::string>{""});
    EXPECT_EQ(app.ask("ping").at("result"), Value{Map{}});
}

TEST(McpServer, OffersOnlyTheToolsOfItsTier) {
    const App observe{Tier::Observe};
    EXPECT_EQ(observe.listed(),
              (std::vector<std::string>{"ui_windows", "ui_snapshot", "ui_find", "ui_wait_for",
                                        "ui_screenshot", "properties_get", "commands_list"}));
    EXPECT_TRUE(
        isError(observe.call("ui_perform", {{"id", Value{"root/ok"}}, {"action", Value{"click"}}})))
        << "not at this tier";
    EXPECT_TRUE(observe.log.empty());
    const App command{Tier::Command};
    EXPECT_EQ(command.listed().size(), 10U) << "ui_perform, properties_set and command_invoke too";
}

TEST(McpServer, ShowsTheTreeAndFindsWidgets) {
    const App app{Tier::Observe};
    const Value tree = app.call("ui_snapshot").at("structuredContent");
    EXPECT_EQ(tree.at("id"), Value{"root"});
    const auto* children = tree.at("children").as<Value::Array>();
    ASSERT_NE(children, nullptr);
    ASSERT_EQ(children->size(), 1U);
    EXPECT_EQ(children->front().at("id"), Value{"root/ok"});
    EXPECT_EQ(children->front().at("bounds"),
              (Value{Value::Array{Value{0.0}, Value{0.0}, Value{40.0}, Value{20.0}}}));
    const Value shallow = app.call("ui_snapshot", {{"depth", Value{0}}}).at("structuredContent");
    EXPECT_EQ(shallow.at("childCount"), Value{std::int64_t{1}});
    const Value found = app.call("ui_find", {{"id", Value{"root/ok"}}}).at("structuredContent");
    EXPECT_EQ(found.at("nodes").as<Value::Array>()->size(), 1U);
    EXPECT_TRUE(isError(app.call("ui_find", {{"id", Value{"root/none"}}})));
}

TEST(McpServer, ActsOnWidgetsAndKeepsAnAuditLog) {
    App app{Tier::Interact};
    const Value done =
        app.call("ui_perform", {{"id", Value{"root/ok"}}, {"action", Value{"click"}}});
    EXPECT_FALSE(isError(done)) << coil::json::serialize(done);
    ASSERT_FALSE(app.log.empty());
    EXPECT_TRUE(std::ranges::any_of(app.log, [](const auto& delivery) {
        return delivery.receiver == "ok" && delivery.type == "PointerDown";
    }));
    EXPECT_TRUE(
        isError(app.call("ui_perform", {{"id", Value{"root/ok"}}, {"action", Value{"fly"}}})));
    ASSERT_EQ(app.audited.size(), 2U);
    EXPECT_TRUE(app.audited.front().starts_with("mcp: ui_perform ")) << app.audited.front();
    EXPECT_TRUE(app.audited.front().ends_with("-> ok"));
    EXPECT_TRUE(app.audited.back().contains("InvalidArgument"));
}

TEST(McpServer, ScreenshotsComeAsPngImages) {
    const App app{Tier::Observe};
    const Value result = app.call("ui_screenshot");
    const auto* content = result.at("content").as<Value::Array>();
    ASSERT_NE(content, nullptr);
    ASSERT_EQ(content->size(), 1U);
    EXPECT_EQ(content->front().at("type"), Value{"image"});
    EXPECT_EQ(content->front().at("mimeType"), Value{"image/png"});
    EXPECT_EQ(content->front().at("data"), Value{"AQID"});
}

TEST(McpServer, RunsOnlyTheCommandsItIsAllowed) {
    const App app{Tier::Command};
    const Value commands = app.call("commands_list").at("structuredContent").at("commands");
    ASSERT_NE(commands.as<Value::Array>(), nullptr);
    EXPECT_EQ(commands.as<Value::Array>()->size(), 1U) << "burn is not for agents";
    EXPECT_FALSE(
        isError(app.call("command_invoke", {{"id", Value{"bake"}}, {"args", Value{"bread"}}})));
    EXPECT_EQ(app.baked, std::vector<Value>{Value{"bread"}});
    EXPECT_TRUE(isError(app.call("command_invoke", {{"id", Value{"burn"}}})));
    EXPECT_FALSE(
        isError(app.call("properties_set", {{"path", Value{"oven.heat"}}, {"value", Value{180}}})));
    EXPECT_EQ(app.call("properties_get", {{"path", Value{"oven.heat"}}})
                  .at("structuredContent")
                  .at("value"),
              Value{180});
}

TEST(McpServer, MalformedMessagesGetJsonRpcErrors) {
    const App app{Tier::Observe};
    const auto code = [&app](std::string_view message) {
        return coil::json::parse(app.server->handle(message))
            .value_or(Value{})
            .at("error")
            .at("code")
            .valueOr(std::int64_t{0});
    };
    EXPECT_EQ(code("{nope"), -32700);
    EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":1,"method":"resources/list"})"), -32601);
    EXPECT_EQ(code(R"([1, 2])"), -32600);
    EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{}})"), -32602);
}

/// The result in `answer`, a JSON-RPC answer as text.
Value resultOf(const std::optional<std::string>& answer) {
    return coil::json::parse(answer.value_or("")).value_or(Value{}).at("result");
}

TEST(McpServer, WaitsForAConditionThatHoldsAlready) {
    const App app{Tier::Observe};
    const Value met =
        app.call("ui_wait_for", {{"id", Value{"root/ok"}}, {"until", Value{"enabled"}}});
    EXPECT_FALSE(isError(met));
    const std::string text =
        met.at("content").as<Value::Array>() != nullptr
            ? met.at("content").as<Value::Array>()->front().at("text").valueOr(std::string{})
            : std::string{};
    EXPECT_TRUE(text.contains("\"met\":true")) << text;
    EXPECT_TRUE(text.contains("root/ok")) << text;
}

TEST(McpServer, AWaitAnswersOnceTheConditionHolds) {
    App app{Tier::Observe};
    const std::string request =
        App::callRequest("ui_wait_for", {{"id", Value{"root/ok"}}, {"until", Value{"disabled"}}});
    EXPECT_EQ(app.server->respond(request), std::nullopt) << "not yet";
    app.now += std::chrono::milliseconds{300};
    EXPECT_EQ(app.server->respond(request), std::nullopt);
    EXPECT_TRUE(app.audited.empty()) << "logged once, when it is over";
    app.ok->setEnabled(false);
    const Value result = resultOf(app.server->respond(request));
    EXPECT_FALSE(isError(result));
    ASSERT_EQ(app.audited.size(), 1U);
    EXPECT_TRUE(app.audited.front().starts_with("mcp: ui_wait_for"));
}

TEST(McpServer, AWaitFailsWhenItsTimeIsUp) {
    App app{Tier::Observe};
    const std::string request = App::callRequest(
        "ui_wait_for", {{"id", Value{"root/missing"}}, {"timeout_ms", Value{1000}}});
    EXPECT_EQ(app.server->respond(request), std::nullopt);
    app.now += std::chrono::milliseconds{1000};
    EXPECT_TRUE(isError(resultOf(app.server->respond(request))));
    EXPECT_EQ(app.server->respond(request), std::nullopt) << "the same message again starts anew";
    EXPECT_TRUE(isError(app.call("ui_wait_for", {{"id", Value{"root/missing"}}})))
        << "handle() never waits";
    EXPECT_TRUE(
        isError(app.call("ui_wait_for", {{"id", Value{"root/ok"}}, {"until", Value{"soon"}}})))
        << "an unknown condition";
    EXPECT_FALSE(isError(
        app.call("ui_wait_for", {{"id", Value{"root/missing"}}, {"until", Value{"gone"}}})));
}

/// Whether `server` offers the tool `name`.
bool offers(const McpServer& server, std::string_view name) {
    return std::ranges::contains(server.tools(), name);
}

/// Runs the command `id` through `server` with `args`: whether it failed.
bool invokeFails(McpServer& server, std::string_view id, const Value& args = Value{}) {
    return isError(resultOf(server.respond(
        App::callRequest("command_invoke", {{"id", Value{std::string{id}}}, {"args", args}}))));
}

TEST(McpServer, CommandsOfferedThroughAutomationComeAndGo) {
    App app{Tier::Command};
    McpServer server{app.automation, ServerOptions{.tier = Tier::Command}};
    EXPECT_FALSE(offers(server, "command_invoke")) << "nothing offered yet";
    {
        const coil::automation::ScopedCommands offer{
            &app.automation, app.router, app.store, {"bake"}};
        EXPECT_TRUE(offers(server, "command_invoke") && offers(server, "properties_get"));
        EXPECT_FALSE(invokeFails(server, "bake", Value{"sky"}));
        EXPECT_EQ(app.baked, std::vector<Value>{Value{"sky"}});
        EXPECT_TRUE(invokeFails(server, "burn")) << "not allowed";
    }
    EXPECT_FALSE(offers(server, "command_invoke")) << "withdrawn";
}

} // namespace
