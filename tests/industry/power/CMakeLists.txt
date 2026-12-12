# tests/industry/power — тесты задачи M6-POWER-01 (энергосеть).
#
# Зона: tests/industry/power/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# Собирать: cmake --build build/tasks/M6-POWER-01 --target industry_power_tests
# Тест:     ctest --test-dir build/tasks/M6-POWER-01 -R industry_power

add_executable(industry_power_tests test_power_grid.cpp)

target_include_directories(
    industry_power_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/industry/power"
            "${PROJECT_SOURCE_DIR}/tests/integration")

# core/data/industry приходят транзитивно из industry_power.
target_link_libraries(industry_power_tests PRIVATE industry_power)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(industry_power_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(industry_power_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(industry_power_tests PRIVATE test_main.cpp)
    target_compile_definitions(industry_power_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(industry_power_tests)

set_target_properties(
    industry_power_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/industry")

add_test(NAME industry_power COMMAND industry_power_tests)
set_tests_properties(industry_power PROPERTIES TIMEOUT 120 LABELS "unit;industry")
