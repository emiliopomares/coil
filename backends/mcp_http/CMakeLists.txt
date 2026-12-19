find_package(httplib CONFIG REQUIRED)
find_package(Threads REQUIRED)

# cpp-httplib stays private: it never reaches users of the backend (ADR-0018 O-10).
coil_add_backend(mcp_http
    SOURCES src/http_transport.cpp src/stdio_transport.cpp
    DEPENDS coil::foundation
    PRIVATE_DEPENDS httplib::httplib Threads::Threads)

add_subdirectory(tests)
