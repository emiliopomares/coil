// HttpTransport: real requests over loopback, answered on the test's thread as on a UI thread.
#include <coil/foundation/error.hpp>
#include <coil/mcp_http/http_transport.hpp>

#include <httplib.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <deque>
#include <format>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using coil::mcp_http::HttpOptions;
using coil::mcp_http::HttpTransport;

/// The UI thread's queue: tasks posted from the server's threads, run by the test.
struct UiThread {
    void post(std::function<void()> task) {
        const std::scoped_lock lock{mutex};
        tasks.push_back(std::move(task));
    }

    void runPending() {
        std::deque<std::function<void()>> now;
        {
            const std::scoped_lock lock{mutex};
            now.swap(tasks);
        }
        for (const auto& task : now) {
            task();
        }
    }

    std::mutex mutex;
    std::deque<std::function<void()>> tasks;
};

struct Answer {
    int status = 0;
    std::string body;
};

/// What `transport` answers to `body` with `headers`.
Answer request(std::uint16_t port, const std::string& body, const httplib::Headers& headers) {
    httplib::Client client{"127.0.0.1", port};
    const httplib::Result result = client.Post("/mcp", headers, body, "application/json");
    return result ? Answer{.status = result->status, .body = result->body} : Answer{};
}

/// Sends `body` to `transport` with `headers` from another thread, running the UI tasks meanwhile.
Answer post(UiThread& ui, const HttpTransport& transport, const std::string& body,
            const httplib::Headers& headers) {
    std::future<Answer> answer =
        std::async(std::launch::async, &request, transport.port(), body, headers);
    while (answer.wait_for(std::chrono::milliseconds{5}) != std::future_status::ready) {
        ui.runPending();
    }
    return answer.get();
}

struct Harness {
    Harness() {
        auto started = HttpTransport::start(
            HttpOptions{.token = "secret"},
            [this](std::function<void()> task) { ui.post(std::move(task)); },
            [this](const std::string& message) {
                heard.push_back(message);
                return message == "note" ? std::string{} : "{\"echo\":" + message + "}";
            });
        EXPECT_TRUE(started.has_value());
        transport = std::move(started).value_or(nullptr);
    }

    [[nodiscard]] Answer send(const std::string& body, const httplib::Headers& headers) {
        return post(ui, *transport, body, headers);
    }

    UiThread ui;
    std::vector<std::string> heard;
    std::unique_ptr<HttpTransport> transport;
};

/// The headers of a request with the right token.
httplib::Headers authorized() {
    return {{"Authorization", "Bearer secret"}};
}

TEST(HttpTransport, AnswersOnTheUiThreadWhatTheHandlerSays) {
    Harness h;
    ASSERT_NE(h.transport, nullptr);
    EXPECT_NE(h.transport->port(), 0);
    EXPECT_EQ(h.transport->url(), std::format("http://127.0.0.1:{}/mcp", h.transport->port()));
    const Answer answer = h.send("1", authorized());
    EXPECT_EQ(answer.status, 200);
    EXPECT_EQ(answer.body, "{\"echo\":1}");
    EXPECT_EQ(h.heard, std::vector<std::string>{"1"});
    EXPECT_EQ(h.send("note", authorized()).status, 202) << "no answer: accepted";
}

TEST(HttpTransport, RefusesRequestsWithoutTheTokenOrFromAnotherSite) {
    Harness h;
    ASSERT_NE(h.transport, nullptr);
    EXPECT_EQ(h.send("1", {}).status, 401);
    EXPECT_EQ(h.send("1", {{"Authorization", "Bearer wrong"}}).status, 401);
    httplib::Headers foreign = authorized();
    foreign.emplace("Origin", "http://evil.example");
    EXPECT_EQ(h.send("1", foreign).status, 403);
    httplib::Headers local = authorized();
    local.emplace("Origin", "http://localhost:6274");
    EXPECT_EQ(h.send("1", local).status, 200);
    EXPECT_EQ(h.heard.size(), 1U) << "refused requests never reach the handler";
}

TEST(HttpTransport, AHandlerWithNoAnswerYetIsAskedAgainUntilItHasOne) {
    UiThread ui;
    int asked = 0;
    auto started = HttpTransport::start(
        HttpOptions{.token = "secret"},
        [&ui](std::function<void()> task) { ui.post(std::move(task)); },
        [&asked](const std::string&) -> std::optional<std::string> {
            return ++asked < 3 ? std::nullopt : std::optional<std::string>{"{\"done\":true}"};
        });
    ASSERT_TRUE(started.has_value());
    const Answer answer = post(ui, **started, "1", authorized());
    EXPECT_EQ(answer.status, 200);
    EXPECT_EQ(answer.body, "{\"done\":true}");
    EXPECT_EQ(asked, 3);
}

TEST(HttpTransport, AnAnswerThatNeverComesTimesOut) {
    UiThread ui;
    auto started = HttpTransport::start(
        HttpOptions{.token = "secret", .timeout = std::chrono::milliseconds{200}},
        [&ui](std::function<void()> task) { ui.post(std::move(task)); },
        [](const std::string&) -> std::optional<std::string> { return std::nullopt; });
    ASSERT_TRUE(started.has_value());
    EXPECT_EQ(post(ui, **started, "1", authorized()).status, 503);
}

TEST(HttpTransport, MakesATokenWhenGivenNone) {
    UiThread ui;
    auto started = HttpTransport::start(
        {}, [&ui](std::function<void()> task) { ui.post(std::move(task)); },
        [](const std::string&) { return std::string{"{}"}; });
    ASSERT_TRUE(started.has_value());
    EXPECT_EQ((*started)->token().size(), 32U);
}

TEST(HttpTransport, APortInUseIsNotShared) {
    Harness h;
    ASSERT_NE(h.transport, nullptr);
    UiThread ui;
    auto second = HttpTransport::start(
        HttpOptions{.port = h.transport->port()},
        [&ui](std::function<void()> task) { ui.post(std::move(task)); },
        [](const std::string&) { return std::string{}; });
    ASSERT_FALSE(second.has_value());
    EXPECT_EQ(second.error().code(), coil::foundation::ErrorCode::Unavailable);
}

} // namespace
