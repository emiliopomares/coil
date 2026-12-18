#include <coil/core/command_router.hpp>
#include <coil/core/property_store.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/value.hpp>
#include <coil/tasks/async_result.hpp>
#include <coil/tasks/testing/manual_promise.hpp>
#include <coil/tasks/testing/manual_ui_dispatcher.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using coil::core::Command;
using coil::core::CommandContext;
using coil::core::CommandPolicy;
using coil::core::CommandRouter;
using coil::core::PropertyStore;
using coil::core::WidgetHandle;
using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::Value;
using coil::tasks::AsyncResult;

class Probe final : public coil::core::Widget {
public:
    explicit Probe(coil::core::UiContext& ui)
        : Widget(ui) {}
};

/// A router with the command "bake", which the test finishes by hand.
struct Bakery {
    /// One command that was started.
    struct Started {
        Value args;
        std::function<void(double)> report;
        WidgetHandle source;
        std::unique_ptr<coil::tasks::testing::ManualPromise<Value>> promise;
    };

    explicit Bakery(CommandPolicy policy = CommandPolicy::IgnoreWhileRunning) {
        router->add(
            "bake",
            [this](const Command& command, const CommandContext& call) {
                started.push_back(
                    {.args = command.args,
                     .report = call.reportProgress,
                     .source = call.source,
                     .promise = std::make_unique<coil::tasks::testing::ManualPromise<Value>>()});
                return started.back().promise->takeResult();
            },
            policy);
    }

    /// Sends "bake" with `what`; its outcome goes to `outcomes`, after `what`.
    [[nodiscard]] Expected<void> bake(const char* what, WidgetHandle source = {}) {
        return router->send(
            {.id = "bake", .args = Value{what}},
            [this, what](const Expected<Value>& outcome) {
                outcomes.push_back(std::format(
                    "{}: {}", what,
                    outcome ? outcome->valueOr(std::string{"?"})
                            : std::string{coil::foundation::toString(outcome.error().code())}));
            },
            source);
    }

    /// The oldest command succeeds with `result`.
    void complete(std::size_t which, const char* result) {
        EXPECT_TRUE(started.at(which).promise->complete(Value{result}));
        static_cast<void>(ui.runPending());
    }

    [[nodiscard]] Value property(std::string_view what) const {
        return store.get(CommandRouter::property("bake", what));
    }

    coil::core::UiContext context;
    coil::tasks::testing::ManualUiDispatcher ui;
    PropertyStore store;
    std::unique_ptr<CommandRouter> router = std::make_unique<CommandRouter>(context, ui, store);
    std::vector<Started> started;
    std::vector<std::string> outcomes;
};

TEST(CommandRouter, RunsACommandAndTellsWhatItCameTo) {
    Bakery bakery;
    ASSERT_TRUE(bakery.bake("bread").has_value());
    ASSERT_EQ(bakery.started.size(), 1U);
    EXPECT_EQ(bakery.started.front().args, Value{"bread"});
    EXPECT_TRUE(bakery.router->isRunning("bake"));
    EXPECT_EQ(bakery.property("running"), Value{true});

    EXPECT_TRUE(bakery.started.front().promise->complete(Value{"crusty"}));
    EXPECT_TRUE(bakery.outcomes.empty()) << "only the dispatcher tells";
    EXPECT_EQ(bakery.ui.runPending(), 1U);
    EXPECT_EQ(bakery.outcomes, std::vector<std::string>{"bread: crusty"});
    EXPECT_FALSE(bakery.router->isRunning("bake"));
    EXPECT_TRUE(bakery.property("running").isNull());
}

TEST(CommandRouter, ListsItsCommands) {
    Bakery bakery;
    bakery.router->add("ice", [](const Command&, const CommandContext&) {
        return AsyncResult<Value>::ready(Value{});
    });
    EXPECT_EQ(bakery.router->commands(), (std::vector<std::string>{"bake", "ice"}));
}

TEST(CommandRouter, RefusesWhatNothingHandles) {
    Bakery bakery;
    const Expected<void> sent = bakery.router->send({.id = "fry", .args = {}});
    ASSERT_FALSE(sent.has_value());
    EXPECT_EQ(sent.error().code(), ErrorCode::NotFound);
}

TEST(CommandRouter, AHandlerMayBeDoneAtOnce) {
    Bakery bakery;
    bakery.router->add("echo", [](const Command& command, const CommandContext& /*call*/) {
        return AsyncResult<Value>::ready(command.args);
    });
    std::optional<Value> heard;
    EXPECT_TRUE(
        bakery.router
            ->send({.id = "echo", .args = Value{1}},
                   [&heard](const Expected<Value>& outcome) { heard = outcome.value_or(Value{}); })
            .has_value());
    EXPECT_FALSE(heard.has_value()) << "never before send() returns";
    static_cast<void>(bakery.ui.runPending());
    EXPECT_EQ(heard, Value{1});
}

TEST(CommandRouter, ShowsProgressAndErrors) {
    Bakery bakery;
    ASSERT_TRUE(bakery.bake("bread").has_value());
    const std::function<void(double)> report = bakery.started.front().report;
    EXPECT_TRUE(bakery.property("progress").isNull());
    report(0.5);
    EXPECT_TRUE(bakery.property("progress").isNull()) << "may come from any thread";
    static_cast<void>(bakery.ui.runPending());
    EXPECT_EQ(bakery.property("progress"), Value{0.5});

    EXPECT_TRUE(bakery.started.front().promise->fail(
        coil::foundation::Error{ErrorCode::Unavailable, "no oven"}));
    static_cast<void>(bakery.ui.runPending());
    EXPECT_EQ(bakery.property("lastError"), Value{"Unavailable: no oven"});
    EXPECT_TRUE(bakery.property("progress").isNull());
    report(0.9);
    static_cast<void>(bakery.ui.runPending());
    EXPECT_TRUE(bakery.property("progress").isNull()) << "it is over";

    ASSERT_TRUE(bakery.bake("cake").has_value());
    bakery.complete(1, "sweet");
    EXPECT_TRUE(bakery.property("lastError").isNull());
}

TEST(CommandRouter, CancellingStopsTheWork) {
    Bakery bakery;
    ASSERT_TRUE(bakery.bake("bread").has_value());
    bakery.router->cancel("bake");
    EXPECT_TRUE(bakery.started.front().promise->cancelRequested());
    EXPECT_TRUE(bakery.property("running").isNull());
    EXPECT_FALSE(bakery.started.front().promise->complete(Value{"late"}));
    static_cast<void>(bakery.ui.runPending());
    EXPECT_EQ(bakery.outcomes, std::vector<std::string>{"bread: Cancelled"});
    EXPECT_TRUE(bakery.property("lastError").isNull());
    bakery.router->cancel("bake"); // Nothing to cancel.
    EXPECT_EQ(bakery.ui.runPending(), 0U);
}

TEST(CommandRouter, RefusesASecondByDefault) {
    Bakery bakery;
    ASSERT_TRUE(bakery.bake("bread").has_value());
    const Expected<void> second = bakery.bake("cake");
    ASSERT_FALSE(second.has_value());
    EXPECT_EQ(second.error().code(), ErrorCode::Unavailable);
    bakery.complete(0, "crusty");
    EXPECT_EQ(bakery.outcomes, std::vector<std::string>{"bread: crusty"});
    EXPECT_TRUE(bakery.bake("cake").has_value());
}

TEST(CommandRouter, OneCanTakeThePlaceOfThePrevious) {
    Bakery bakery{CommandPolicy::CancelPrevious};
    ASSERT_TRUE(bakery.bake("bread").has_value());
    ASSERT_TRUE(bakery.bake("cake").has_value());
    EXPECT_TRUE(bakery.started.front().promise->cancelRequested());
    bakery.complete(1, "sweet");
    EXPECT_EQ(bakery.outcomes, (std::vector<std::string>{"bread: Cancelled", "cake: sweet"}));
}

TEST(CommandRouter, OneCanWaitForThePrevious) {
    Bakery bakery{CommandPolicy::Queue};
    ASSERT_TRUE(bakery.bake("bread").has_value());
    ASSERT_TRUE(bakery.bake("cake").has_value());
    ASSERT_TRUE(bakery.bake("pie").has_value());
    EXPECT_EQ(bakery.started.size(), 1U);
    int changes = 0;
    const PropertyStore::Binding binding = bakery.store.bind(
        CommandRouter::property("bake", "running"), [&changes](const Value&) { ++changes; });
    bakery.complete(0, "crusty");
    ASSERT_EQ(bakery.started.size(), 2U);
    EXPECT_EQ(bakery.started.back().args, Value{"cake"});
    EXPECT_EQ(changes, 1) << "it runs on between the two";
    bakery.router->cancel("bake");
    static_cast<void>(bakery.ui.runPending());
    EXPECT_EQ(bakery.started.size(), 2U) << "the queue went too";
    EXPECT_EQ(bakery.outcomes,
              (std::vector<std::string>{"bread: crusty", "cake: Cancelled", "pie: Cancelled"}));
}

TEST(CommandRouter, SeveralCanRunAtOnce) {
    Bakery bakery{CommandPolicy::Allow};
    ASSERT_TRUE(bakery.bake("bread").has_value());
    ASSERT_TRUE(bakery.bake("cake").has_value());
    bakery.complete(1, "sweet");
    EXPECT_TRUE(bakery.router->isRunning("bake"));
    EXPECT_EQ(bakery.property("running"), Value{true});
    bakery.complete(0, "crusty");
    EXPECT_TRUE(bakery.property("running").isNull());
    EXPECT_EQ(bakery.outcomes, (std::vector<std::string>{"cake: sweet", "bread: crusty"}));
}

TEST(CommandRouter, AWidgetThatIsGoneIsNotTold) {
    Bakery bakery;
    auto widget = std::make_unique<Probe>(bakery.context);
    ASSERT_TRUE(bakery.bake("bread", widget->handle()).has_value());
    EXPECT_EQ(bakery.started.front().source, widget->handle());
    bakery.complete(0, "crusty");
    EXPECT_EQ(bakery.outcomes.size(), 1U);
    ASSERT_TRUE(bakery.bake("cake", widget->handle()).has_value());
    widget.reset();
    bakery.complete(1, "sweet");
    EXPECT_EQ(bakery.outcomes.size(), 1U);
    EXPECT_FALSE(bakery.router->isRunning("bake")) << "the command itself went on";
}

TEST(CommandRouter, GoingAwayCancelsAndTellsNobody) {
    Bakery bakery;
    ASSERT_TRUE(bakery.bake("bread").has_value());
    const std::function<void(double)> report = bakery.started.front().report;
    bakery.router.reset();
    EXPECT_TRUE(bakery.started.front().promise->cancelRequested());
    report(0.5);
    static_cast<void>(bakery.ui.runPending());
    EXPECT_TRUE(bakery.outcomes.empty());
}

} // namespace
