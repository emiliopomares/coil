// coil::mcp helpers: base64 and key names.
#include <coil/mcp/mcp_server.hpp>
#include <coil/platform/input_source.hpp>

#include <gtest/gtest.h>

#include <cstddef>

namespace {

TEST(McpHelpers, Base64AndKeyNames) {
    using coil::mcp::base64;
    EXPECT_EQ(base64({}), "");
    EXPECT_EQ(base64({std::byte{'M'}}), "TQ==");
    EXPECT_EQ(base64({std::byte{'M'}, std::byte{'a'}}), "TWE=");
    EXPECT_EQ(base64({std::byte{'M'}, std::byte{'a'}, std::byte{'n'}}), "TWFu");
    EXPECT_EQ(coil::mcp::keyNamed("Enter").value_or(coil::platform::Key::A),
              coil::platform::Key::Enter);
    EXPECT_EQ(coil::mcp::keyNamed("Super").value_or(coil::platform::Key::A),
              coil::platform::Key::Super);
    EXPECT_FALSE(coil::mcp::keyNamed("Hyper").has_value());
}

} // namespace
