# tests/core/tasks — тесты пула потоков и графа задач (M1-TASKS-01/02).
#
# Зона: tests/core/tasks/** (AGENTS.md §2). Файл подключается автоматически
# через tests/CMakeLists.txt (`tests/*/*/CMakeLists.txt`), корневой CMake и
# tests/CMakeLists.txt не трогаются.
#
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: системный или
# скачанный Catch2, иначе встроенный mini-раннер.

add_executable(core_tasks_tests test_task_pool.cpp test_task_graph.cpp)

target_include_directories(
    core_tasks_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/core/tasks")

target_link_libraries(core_tasks_tests PRIVATE core_tasks)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(core_tasks_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(core_tasks_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(core_tasks_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_include_directories(core_tasks_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(core_tasks_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(core_tasks_tests)

set_target_properties(
    core_tasks_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME core_tasks COMMAND core_tasks_tests)
set_tests_properties(core_tasks PROPERTIES TIMEOUT 120 LABELS "unit;core")
