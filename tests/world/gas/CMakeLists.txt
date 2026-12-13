# tests/world/gas — тесты газов, вентиляции и утечек (M9-GAS-02).
#
# Зона: tests/world/gas/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# `world_gas` линкуется явно, `world` — для символов World::at/mark_dirty
# (world агрегирует world_gas, поэтому обе цели идут рядом; world_gas первой,
# чтобы её ссылки на World резолвились из libworld).
#
# Собирать: cmake --build build/tasks/M9-GAS-02 --target world_gas_tests
# Тест:     ctest --test-dir build/tasks/M9-GAS-02 -R world_gas

add_executable(world_gas_tests test_gas.cpp test_gas_vent.cpp)

target_include_directories(
    world_gas_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/world/gas"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(world_gas_tests PRIVATE world_gas world)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(world_gas_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(world_gas_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(world_gas_tests PRIVATE test_main.cpp)
    target_compile_definitions(world_gas_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(world_gas_tests)

set_target_properties(
    world_gas_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/world")

add_test(NAME world_gas COMMAND world_gas_tests)
set_tests_properties(world_gas PROPERTIES TIMEOUT 120 LABELS "unit;world;perf")
