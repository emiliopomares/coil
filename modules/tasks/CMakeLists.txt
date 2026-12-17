find_package(Threads REQUIRED)
coil_add_module(tasks
    SOURCES src/async_result.cpp src/task_scheduler.cpp src/thread_pool.cpp src/ui_dispatcher.cpp
            src/ui_task_queue.cpp
    DEPENDS coil::foundation Threads::Threads)

# Test-support library: fakes for the tasks types (header-only). Linked only by test executables.
add_library(coil_tasks_testing INTERFACE)
add_library(coil::tasks_testing ALIAS coil_tasks_testing)
target_include_directories(coil_tasks_testing INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/testing/include)
target_link_libraries(coil_tasks_testing INTERFACE coil::tasks)

add_subdirectory(tests)
