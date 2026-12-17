coil_add_tests(tasks
    SOURCES async_result_test.cpp manual_promise_test.cpp ui_dispatcher_test.cpp then_test.cpp task_scheduler_test.cpp
    DEPENDS coil::tasks_testing)
