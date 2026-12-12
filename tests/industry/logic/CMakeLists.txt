# tests/industry/logic — тесты задачи M6-LOGIC-01 (логические схемы).
#
# Зона: tests/industry/logic/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# Собирать: cmake --build build/tasks/M6-LOGIC-01 --target industry_logic_tests
# Тест:     ctest --test-dir build/tasks/M6-LOGIC-01 -R industry_logic

add_executable(industry_logic_tests test_logic.cpp)

# logic.hpp — приватный заголовок зоны (публичный API — только
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    industry_logic_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/industry/logic")

# core/data/industry приходят транзитивно из industry_logic.
target_link_libraries(industry_logic_tests PRIVATE industry_logic)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(industry_logic_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(industry_logic_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(industry_logic_tests PRIVATE test_main.cpp)
    target_include_directories(industry_logic_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(industry_logic_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(industry_logic_tests)

set_target_properties(
    industry_logic_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/industry")

add_test(NAME industry_logic COMMAND industry_logic_tests)
set_tests_properties(industry_logic PROPERTIES TIMEOUT 120 LABELS "unit;industry")
