# What the examples share: agent access over MCP (ADR-0016), off unless --mcp is given.
add_library(coil_example_agent_access src/agent_access.cpp)
target_include_directories(coil_example_agent_access PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(coil_example_agent_access
    PUBLIC coil::automation coil::mcp coil::mcp_http coil::tasks coil::platform
    PRIVATE coil::image_spng)
coil_set_warnings(coil_example_agent_access)
add_library(coil::example_agent_access ALIAS coil_example_agent_access)

add_subdirectory(tests)
