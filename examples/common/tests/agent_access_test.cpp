// agent_access::fromArguments: which ways in the command line opens, and on what tier.
#include <coil/foundation/error.hpp>
#include <coil/mcp/mcp_server.hpp>

#include <agent_access/agent_access.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using agent_access::Options;

/// What `arguments` (after the program's name) ask for.
coil::Expected<std::optional<Options>> parse(std::vector<std::string> arguments) {
    arguments.insert(arguments.begin(), "example");
    std::vector<char*> pointers;
    pointers.reserve(arguments.size());
    for (std::string& argument : arguments) {
        pointers.push_back(argument.data());
    }
    return agent_access::fromArguments(std::span<char* const>{pointers});
}

struct Ways {
    bool http = false;
    bool stdio = false;
    std::uint16_t port = 0;
    coil::mcp::Tier tier = coil::mcp::Tier::Interact;

    friend bool operator==(const Ways&, const Ways&) = default;
};

/// The ways in `arguments` open, or nullopt for agent access off; fails the test on an error.
std::optional<Ways> waysIn(std::vector<std::string> arguments) {
    const auto options = parse(std::move(arguments));
    EXPECT_TRUE(options.has_value());
    if (!options.has_value() || !options->has_value()) {
        return std::nullopt;
    }
    const Options& open = **options;
    return Ways{.http = open.http, .stdio = open.stdio, .port = open.port, .tier = open.tier};
}

TEST(AgentAccessOptions, StayOffUnlessAskedFor) {
    EXPECT_EQ(waysIn({}), std::nullopt);
    EXPECT_EQ(waysIn({"--software", "folder"}), std::nullopt);
    EXPECT_FALSE(agent_access::takesStandardOutput(std::nullopt));
}

TEST(AgentAccessOptions, McpListensOverHttpAndATierOrPortAloneMeansIt) {
    EXPECT_EQ(waysIn({"--mcp"}), (Ways{.http = true}));
    EXPECT_EQ(waysIn({"--mcp-tier=command"}),
              (Ways{.http = true, .tier = coil::mcp::Tier::Command}));
    EXPECT_EQ(waysIn({"--mcp-port=4100"}), (Ways{.http = true, .port = 4100}));
}

TEST(AgentAccessOptions, StdioAloneTakesStandardOutputAndNoPort) {
    EXPECT_EQ(waysIn({"--mcp-stdio", "--mcp-tier=observe"}),
              (Ways{.stdio = true, .tier = coil::mcp::Tier::Observe}));
    const auto options = parse({"--mcp-stdio"});
    ASSERT_TRUE(options.has_value());
    EXPECT_TRUE(agent_access::takesStandardOutput(*options));
}

TEST(AgentAccessOptions, StdioAndHttpTogetherOnlyWhenBothAreAskedFor) {
    EXPECT_EQ(waysIn({"--mcp-stdio", "--mcp"}), (Ways{.http = true, .stdio = true}));
    EXPECT_EQ(waysIn({"--mcp-port=4100", "--mcp-stdio"}),
              (Ways{.http = true, .stdio = true, .port = 4100}));
}

TEST(AgentAccessOptions, AValueItDoesNotKnowIsAnError) {
    EXPECT_FALSE(parse({"--mcp-tier=admin"}).has_value());
    EXPECT_FALSE(parse({"--mcp-port=http"}).has_value());
}

} // namespace
