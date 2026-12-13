coil_add_tests(render_software
    SOURCES software_render_backend_test.cpp software_text_test.cpp software_surface_test.cpp software_vector_test.cpp
    DEPENDS coil::render_contract coil::render_testing)
