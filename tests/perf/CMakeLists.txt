# tests/perf — перф-сценарии (зона tests/perf/**, AGENTS.md §2).
#
# Подключается автоматически из tests/CMakeLists.txt (GLOB
# `tests/*/CMakeLists.txt`), общий каркас не трогается. Фреймворк выбирается
# так же, как в tests/CMakeLists.txt: системный/скачанный Catch2, иначе
# встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# Собирать: cmake --build build/debug --target perf -j 2
# Тест:     ctest --test-dir build/debug -R perf --output-on-failure
#
# Цель `perf` — агрегат перф-бинарников tests/perf/**: задача M28-PERF-01
# указывает `--target perf` в checks, а до этого файла такой цели в дереве не
# было. Если такую цель объявит кто-то ещё, файл её не дублирует
# (см. `if(NOT TARGET perf)`), а только добавляет свою зависимость.

add_executable(perf_1000_residents test_1000_residents.cpp)

# Заголовки чужих зон подключаются только читающе: тест не копирует ни одну
# систему и не трогает их CMakeLists. Пути перечислены явно, чтобы тест не
# зависел от транзитивных include-путей библиотек.
target_include_directories(
    perf_1000_residents
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/needs"
            "${PROJECT_SOURCE_DIR}/src/sim/mood"
            "${PROJECT_SOURCE_DIR}/src/sim/family"
            "${PROJECT_SOURCE_DIR}/src/sim/skills"
            "${PROJECT_SOURCE_DIR}/src/entities/body"
            "${PROJECT_SOURCE_DIR}/src/entities/medical"
            "${PROJECT_SOURCE_DIR}/tests/integration")

# sim_needs (needs+mood), sim_family (пары/дети; PUBLIC тянет sim_relations и
# sim_skills), entities_body (раны/кровь), entities_medical (лечение).
target_link_libraries(perf_1000_residents PRIVATE sim_needs sim_family entities_body
                                                entities_medical)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(perf_1000_residents PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(perf_1000_residents PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(perf_1000_residents PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(perf_1000_residents PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(perf_1000_residents)

set_target_properties(
    perf_1000_residents
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/perf")

# CTest-имя `perf_1000` из задачи; метка `perf` — чтобы `ctest -R perf` и
# `ctest -L perf` находили сценарий вместе с остальными перф-тестами.
add_test(NAME perf_1000 COMMAND perf_1000_residents)
set_tests_properties(perf_1000 PROPERTIES TIMEOUT 300 LABELS "perf")

# Агрегатная цель из checks задачи: `--target perf` собирает перф-сценарии
# tests/perf/**. Чужие перф-бинарники (entities_medical_perf, trade_perf и др.)
# живут в целях своих зон и сюда не подмешиваются.
if(NOT TARGET perf)
    add_custom_target(perf DEPENDS perf_1000_residents)
    set_target_properties(perf PROPERTIES FOLDER "tests/perf")
else()
    add_dependencies(perf perf_1000_residents)
endif()

# `--target tests` собирает весь набор, включая этот сценарий.
if(TARGET tests)
    add_dependencies(tests perf_1000_residents)
endif()
