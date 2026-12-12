# tests/core/prof — тесты профилировщика и бюджетов (M1-PROF-01).
#
# Зона: tests/core/prof/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt); общий каркас не
# трогается. Выбор Catch2 / mini-раннер наследуется от NEON_TESTS_USE_CATCH2.
#
# Собирать: cmake --build build/tasks/M1-PROF-01 --target core_prof_tests
# Тест:     ctest --test-dir build/tasks/M1-PROF-01 -R core_prof

add_executable(core_prof_tests test_prof.cpp)

target_include_directories(
    core_prof_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/core/prof"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(core_prof_tests PRIVATE core_prof)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(core_prof_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(core_prof_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(core_prof_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(core_prof_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(core_prof_tests)

set_target_properties(
    core_prof_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/core")

add_test(NAME core_prof COMMAND core_prof_tests)
set_tests_properties(core_prof PROPERTIES TIMEOUT 120 LABELS "unit;core")
