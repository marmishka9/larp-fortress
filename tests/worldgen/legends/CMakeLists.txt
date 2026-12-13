# tests/worldgen/legends — тесты задач M8-LEGENDS-01/03
# (зона tests/worldgen/legends/**).
#
# Две цели:
#   * worldgen_legends_tests — функциональные тесты (детерминизм, пустая
#     история, все три типа сущностей, валидность ссылок, сквозной прогон с
#     HistoryGenerator, ограничения config) -> CTest `legends`;
#   * worldgen_legends_perf_tests — перф-кейс 10k событий -> CTest
#     `legends_perf` (бюджет < 20 мс в Debug).
# Фреймворк выбирается как в tests/CMakeLists.txt: Catch2 при наличии, иначе
# встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(worldgen_legends_tests test_legends.cpp)

target_include_directories(
    worldgen_legends_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/worldgen/legends"
            "${PROJECT_SOURCE_DIR}/src/worldgen/history")

target_link_libraries(worldgen_legends_tests PRIVATE worldgen_legends)

add_executable(worldgen_legends_perf_tests test_legends_perf.cpp)

target_include_directories(
    worldgen_legends_perf_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/worldgen/legends"
            "${PROJECT_SOURCE_DIR}/src/worldgen/history")

target_link_libraries(worldgen_legends_perf_tests PRIVATE worldgen_legends)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(worldgen_legends_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(worldgen_legends_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
    target_link_libraries(worldgen_legends_perf_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(worldgen_legends_perf_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(worldgen_legends_tests PRIVATE test_main.cpp)
    target_include_directories(worldgen_legends_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(worldgen_legends_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)

    target_sources(worldgen_legends_perf_tests PRIVATE test_main.cpp)
    target_include_directories(worldgen_legends_perf_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(worldgen_legends_perf_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(worldgen_legends_tests)
neon_set_warnings(worldgen_legends_perf_tests)

set_target_properties(
    worldgen_legends_tests worldgen_legends_perf_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME legends COMMAND worldgen_legends_tests)
add_test(NAME legends_perf COMMAND worldgen_legends_perf_tests)
set_tests_properties(legends PROPERTIES TIMEOUT 180 LABELS "unit;worldgen")
set_tests_properties(legends_perf PROPERTIES TIMEOUT 180 LABELS "unit;worldgen;perf")
