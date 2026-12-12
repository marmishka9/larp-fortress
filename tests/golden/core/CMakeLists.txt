# tests/golden/core — golden-сцена ядра (M1-TESTS-01).
# Зона: tests/golden/core/** (tester). Подхватывается tests/CMakeLists.txt.

add_executable(tests_core_golden test_golden_core.cpp)

target_include_directories(
    tests_core_golden
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/core/ecs"
            "${PROJECT_SOURCE_DIR}/src/core/time"
            "${PROJECT_SOURCE_DIR}/src/core/rng"
            "${PROJECT_SOURCE_DIR}/src/core/events")

target_link_libraries(
    tests_core_golden
    PRIVATE core core_ecs core_time core_rng core_events)

neon_set_warnings(tests_core_golden)

set_target_properties(
    tests_core_golden
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/golden")

add_test(
    NAME core_golden
    COMMAND tests_core_golden --workers=1 --fixed-rng --seed=7 --ticks=1200 --entities=1000)
set_tests_properties(core_golden PROPERTIES TIMEOUT 300 LABELS "golden;core")
