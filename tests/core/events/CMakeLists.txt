# tests/core/events — тесты шины событий, арен и журнала/replay
# (M1-EVENTS-01, M1-EVENTS-02).
#
# Зона: tests/core/events/** (AGENTS.md §2). Файл подключается автоматически
# через tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt).
#
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: системный или
# скачанный Catch2, иначе встроенный mini-раннер.
#
# Собирать: cmake --build build/tasks/M1-EVENTS-02 --target core_events_tests
# Тест:     ctest --test-dir build/tasks/M1-EVENTS-02 -R core_events

add_executable(core_events_tests test_event_bus.cpp test_event_journal.cpp)

find_package(Threads REQUIRED)

target_include_directories(
    core_events_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/core/events")

target_link_libraries(core_events_tests PRIVATE core_events Threads::Threads)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(core_events_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(core_events_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(core_events_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_include_directories(core_events_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(core_events_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(core_events_tests)

set_target_properties(
    core_events_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/core")

add_test(NAME core_events COMMAND core_events_tests)
set_tests_properties(core_events PROPERTIES TIMEOUT 120 LABELS "unit;core")
