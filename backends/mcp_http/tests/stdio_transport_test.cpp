// StdioTransport: messages read from a stream on its thread, answered on the test's thread as on a
// UI thread, the answers written one per line.
#include <coil/mcp_http/stdio_transport.hpp>

#include <gtest/gtest.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <istream>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

using coil::mcp_http::StdioTransport;

/// The UI thread's queue: tasks posted from the reading thread, run by the test when it waits.
class UiThread {
public:
    void post(std::function<void()> task) {
        {
            const std::scoped_lock lock{m_mutex};
            m_tasks.push_back(std::move(task));
        }
        m_posted.notify_all();
    }

    /// Runs the tasks posted, waiting for each, until `done` holds after one.
    void runUntil(const std::function<bool()>& done) {
        while (!done()) {
            std::function<void()> task;
            {
                std::unique_lock lock{m_mutex};
                m_posted.wait(lock, [this] { return !m_tasks.empty(); });
                task = std::move(m_tasks.front());
                m_tasks.pop_front();
            }
            task();
        }
    }

    /// Waits until a task is posted, without running it.
    void waitForATask() {
        std::unique_lock lock{m_mutex};
        m_posted.wait(lock, [this] { return !m_tasks.empty(); });
    }

    void runPending() {
        std::deque<std::function<void()>> now;
        {
            const std::scoped_lock lock{m_mutex};
            now.swap(m_tasks);
        }
        for (const auto& task : now) {
            task();
        }
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_posted;
    std::deque<std::function<void()>> m_tasks;
};

/// What the handler saw and the transport wrote.
struct Session {
    UiThread ui;
    std::vector<std::string> handled;
    bool closed = false;

    [[nodiscard]] std::unique_ptr<StdioTransport>
    start(std::istream& in, std::ostream& out,
          std::function<std::optional<std::string>(const std::string&)> answer) {
        return StdioTransport::start(
            in, out, [this](std::function<void()> task) { ui.post(std::move(task)); },
            [this, answer = std::move(answer)](const std::string& message) {
                handled.push_back(message);
                return answer(message);
            },
            [this] { closed = true; });
    }
};

TEST(StdioTransport, AnswersEachLineOnALineOfItsOwnInOrderAndNothingForANotification) {
    std::istringstream in{"{\"id\":1}\n\n{\"note\":true}\r\n{\"id\":2}\r\n"};
    std::ostringstream out;
    Session session;
    {
        const auto transport = session.start(in, out, [](const std::string& message) {
            return message.contains("note") ? std::string{} : "answer to " + message;
        });
        session.ui.runUntil([&session] { return session.closed; });
    }
    // The blank line is skipped and the carriage returns are dropped; the notification gets
    // nothing.
    EXPECT_EQ(session.handled,
              (std::vector<std::string>{"{\"id\":1}", "{\"note\":true}", "{\"id\":2}"}));
    EXPECT_EQ(out.str(), "answer to {\"id\":1}\nanswer to {\"id\":2}\n");
}

TEST(StdioTransport, AMessageWithNoAnswerYetIsHandedInAgainUntilItHasOne) {
    std::istringstream in{"{\"wait\":true}\n"};
    std::ostringstream out;
    Session session;
    int asked = 0;
    {
        const auto transport =
            session.start(in, out, [&asked](const std::string&) -> std::optional<std::string> {
                ++asked;
                if (asked < 3) {
                    return std::nullopt;
                }
                return std::string{"met"};
            });
        session.ui.runUntil([&session] { return session.closed; });
    }
    EXPECT_EQ(asked, 3);
    EXPECT_EQ(out.str(), "met\n");
}

TEST(StdioTransport, TheEndOfTheInputIsReportedOnceOnTheUiThread) {
    std::istringstream in{""};
    std::ostringstream out;
    Session session;
    {
        const auto transport =
            session.start(in, out, [](const std::string&) { return std::string{"never"}; });
        session.ui.runUntil([&session] { return session.closed; });
    }
    session.ui.runPending();
    EXPECT_TRUE(session.closed);
    EXPECT_TRUE(session.handled.empty());
    EXPECT_TRUE(out.str().empty());
}

TEST(StdioTransport, OnceStoppedItHandlesAndWritesNothingMore) {
    std::istringstream in{"{\"id\":1}\n{\"id\":2}\n"};
    std::ostringstream out;
    Session session;
    {
        const auto transport =
            session.start(in, out, [](const std::string&) { return std::string{"answer"}; });
        // The first message is on its way to the UI thread, which has not taken it yet.
        session.ui.waitForATask();
    }
    // The stopped transport's task, run late, reaches neither the handler nor the output, and the
    // second message is never read.
    session.ui.runPending();
    EXPECT_TRUE(session.handled.empty());
    EXPECT_FALSE(session.closed);
    EXPECT_TRUE(out.str().empty());
    std::string rest;
    std::getline(in, rest);
    EXPECT_EQ(rest, "{\"id\":2}");
}

} // namespace
