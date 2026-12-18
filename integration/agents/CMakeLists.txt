# Agents' access end to end (ADR-0016): automation and the MCP server over real UiWindows, on the
# fakes. A composition root, like examples/: it combines core, its test support and the renderers'
# fakes, which no single module may.
include(GoogleTest)
add_executable(coil_integration_agents_tests automation_service_test.cpp mcp_server_test.cpp)
target_link_libraries(coil_integration_agents_tests PRIVATE
    coil::automation coil::mcp coil::json coil::core_testing coil::platform_testing
    coil::render_testing coil::tasks_testing GTest::gtest_main)
coil_set_warnings(coil_integration_agents_tests)
if(APPLE)
    target_link_options(coil_integration_agents_tests PRIVATE LINKER:-no_warn_duplicate_libraries)
endif()
gtest_discover_tests(coil_integration_agents_tests)
