coil_add_module(mcp
    SOURCES src/mcp_server.cpp
    DEPENDS coil::automation coil::core coil::json coil::platform)

add_subdirectory(tests)
