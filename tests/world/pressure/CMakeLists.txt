# tests/world/pressure — тесты клеточных жидкостей и давления
# (M9-PRESSURE-01, расширено M9-PRESSURE-02: двери, пробоины, утечки,
# выравнивание, затопление).
#
# Зона: tests/world/pressure/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# `world_pressure` линкуется явно, `world` — для символов World::at/mark_dirty
# (world агрегирует world_pressure, поэтому обе цели идут рядом; world_pressure
# первой, чтобы её ссылки на World резолвились из libworld).
#
# Собирать: cmake --build build/tasks/M9-PRESSURE-02 --target world_pressure_tests
# Тест:     ctest --test-dir build/tasks/M9-PRESSURE-02 -R world_pressure

add_executable(world_pressure_tests test_pressure.cpp test_pressure_flow.cpp)

target_include_directories(
    world_pressure_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/world/pressure"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(world_pressure_tests PRIVATE world_pressure world)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(world_pressure_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(world_pressure_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(world_pressure_tests PRIVATE test_main.cpp)
    target_compile_definitions(world_pressure_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(world_pressure_tests)

set_target_properties(
    world_pressure_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/world")

add_test(NAME world_pressure COMMAND world_pressure_tests)
set_tests_properties(world_pressure PROPERTIES TIMEOUT 180 LABELS "unit;world;perf")
