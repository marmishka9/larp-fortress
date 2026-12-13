# tests/worldgen/history — тесты задач M8-HIST-01 и M8-HISTORY-03
# (зона tests/worldgen/history/**).
#
# Две цели:
#   * worldgen_history_tests — функциональные тесты (детерминизм, диапазон,
#     типы событий, статистика, границы) -> CTest `history`;
#   * worldgen_history_perf_tests — единственный перф-кейс 1024x1024 -> CTest
#     `history_perf` (бюджет < 10 с в Debug).
# Фреймворк выбирается как в tests/CMakeLists.txt: Catch2 при наличии, иначе
# встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(worldgen_history_tests test_history.cpp test_history_names.cpp)

target_include_directories(
    worldgen_history_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/worldgen/history")

target_link_libraries(worldgen_history_tests PRIVATE worldgen_history)

add_executable(worldgen_history_perf_tests test_history_perf.cpp)

target_include_directories(
    worldgen_history_perf_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/worldgen/history")

target_link_libraries(worldgen_history_perf_tests PRIVATE worldgen_history)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(worldgen_history_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(worldgen_history_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
    target_link_libraries(worldgen_history_perf_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(worldgen_history_perf_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(worldgen_history_tests PRIVATE test_main.cpp)
    target_include_directories(worldgen_history_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(worldgen_history_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)

    target_sources(worldgen_history_perf_tests PRIVATE test_main.cpp)
    target_include_directories(worldgen_history_perf_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(worldgen_history_perf_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(worldgen_history_tests)
neon_set_warnings(worldgen_history_perf_tests)

set_target_properties(
    worldgen_history_tests worldgen_history_perf_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME history COMMAND worldgen_history_tests)
add_test(NAME history_perf COMMAND worldgen_history_perf_tests)
set_tests_properties(history PROPERTIES TIMEOUT 180 LABELS "unit;worldgen")
set_tests_properties(history_perf PROPERTIES TIMEOUT 180 LABELS "unit;worldgen;perf")
