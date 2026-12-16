# tests/golden/sim — golden-сцена стека жителя (M46-TEST-01).
#
# Зона: tests/golden/sim/** (tester, AGENTS.md §2). Подхватывается
# tests/CMakeLists.txt автоматически (GLOB `tests/*/*/CMakeLists.txt`).
#
# Сцена — отдельный бинарник с CLI (`--workers=1 --fixed-rng --seed=N`):
# один сид обязан давать один checksum, в том числе между двумя запусками
# процесса. Кросс-процессный прогон делает tools/scenarios/run_scenario.sh
# (два запуска бинарника и сверка `hash=`).
#
# Собирать: cmake --build build/debug --target tests_sim_golden
# Тест:     ctest --test-dir build/debug -R sim_golden --output-on-failure

add_executable(tests_sim_golden test_golden_sim.cpp)

target_include_directories(
    tests_sim_golden
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/core/rng"
            "${PROJECT_SOURCE_DIR}/src/core/time"
            "${PROJECT_SOURCE_DIR}/src/sim/needs"
            "${PROJECT_SOURCE_DIR}/src/sim/mood"
            "${PROJECT_SOURCE_DIR}/src/sim/relations"
            "${PROJECT_SOURCE_DIR}/src/sim/skills"
            "${PROJECT_SOURCE_DIR}/src/sim/family"
            "${PROJECT_SOURCE_DIR}/src/entities/body")

# core_events нужен EventBus-сцене (событие TickBegin на тик), core_time —
# календарь, core_rng — детерминированные потоки.
target_link_libraries(
    tests_sim_golden
    PRIVATE sim_needs sim_family entities_body core core_events core_time core_rng)

neon_set_warnings(tests_sim_golden)

set_target_properties(
    tests_sim_golden
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/golden")

# Две точки CTest: основная сцена (2 игровых дня) и однадневная (календарь).
add_test(
    NAME sim_golden
    COMMAND tests_sim_golden --workers=1 --fixed-rng --seed=7 --ticks=2400 --residents=256)
set_tests_properties(sim_golden PROPERTIES TIMEOUT 300 LABELS "golden;sim")

add_test(
    NAME sim_golden_day
    COMMAND tests_sim_golden --workers=1 --fixed-rng --seed=1234 --ticks=1200 --residents=64)
set_tests_properties(sim_golden_day PROPERTIES TIMEOUT 300 LABELS "golden;sim")

# Граница --residents=9 (kMinResidents): шаблон рёбер (i, i+1, i+8) не даёт
# self-edge и дублей, сцена обязана работать на минимальном населении.
add_test(
    NAME sim_golden_min
    COMMAND tests_sim_golden --workers=1 --fixed-rng --seed=7 --ticks=2400 --residents=9)
set_tests_properties(sim_golden_min PROPERTIES TIMEOUT 300 LABELS "golden;sim")

# `--target tests` собирает весь набор, включая golden-сцену.
if(TARGET tests)
    add_dependencies(tests tests_sim_golden)
endif()
