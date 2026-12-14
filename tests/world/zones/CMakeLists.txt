# tests/world/zones — тесты складских зон (M4-ZONES-01).
#
# Зона: tests/world/zones/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# `world_zones` линкуется явно; `world` не нужен — зоны работают с тайловыми
# координатами и DefId/TagId, но не с World/Tile.
#
# Собирать: cmake --build build/tasks/M4-ZONES-01 --target world_zones_tests
# Тест:     ctest --test-dir build/tasks/M4-ZONES-01 -R zones

add_executable(world_zones_tests test_zones.cpp)

target_include_directories(
    world_zones_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/world/zones"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(world_zones_tests PRIVATE world_zones)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(world_zones_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(world_zones_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(world_zones_tests PRIVATE test_main.cpp)
    target_compile_definitions(world_zones_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(world_zones_tests)

set_target_properties(
    world_zones_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/world")

add_test(NAME zones COMMAND world_zones_tests)
set_tests_properties(zones PROPERTIES TIMEOUT 120 LABELS "unit;world")

# --- перф-тест M4-ZONES-01 / M30-ZONES-02 ---------------------------------
# 1000 зон / 10k запросов < 5 мс Debug и 10k reserve/release/commit
# < 2 мс Debug. Отдельный main без Catch2, чтобы
# бюджет проверялся и при fallback-раннере. Зависимость гарантирует, что сборка
# world_zones_tests собирает и перф-бинарник (иначе `ctest -R zones` упал бы
# без него).
add_executable(world_zones_perf zones_perf.cpp)

target_include_directories(world_zones_perf
                           PRIVATE "${PROJECT_SOURCE_DIR}/include"
                                   "${PROJECT_SOURCE_DIR}/src/world/zones")

target_link_libraries(world_zones_perf PRIVATE world_zones)

neon_set_warnings(world_zones_perf)

set_target_properties(
    world_zones_perf
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/world")

add_test(NAME zones_perf COMMAND world_zones_perf)
set_tests_properties(zones_perf PROPERTIES TIMEOUT 120 LABELS "bench;world;perf")

add_dependencies(world_zones_tests world_zones_perf)
