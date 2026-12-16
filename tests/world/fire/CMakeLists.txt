# tests/world/fire — тесты огня, дыма и тепла (M9-FIRE-01, M9-FIRE-02,
# M46-FIRE-01: мягкое воспламенение, конвекция, пожарные, повтор ожога).
#
# Зона: tests/world/fire/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# `world_fire` линкуется явно, `world` — для символов World::at/mark_dirty
# (world агрегирует world_fire, поэтому обе цели идут рядом; world_fire первой,
# чтобы её ссылки на World резолвились из libworld).
#
# Собирать: cmake --build build/tasks/M9-FIRE-02 --target world_fire_tests
# Тест:     ctest --test-dir build/tasks/M9-FIRE-02 -R world_fire

add_executable(world_fire_tests
               test_fire.cpp
               test_fire_wind.cpp
               test_fire_suppression.cpp
               test_fire_cooling.cpp)

target_include_directories(
    world_fire_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/world/fire"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(world_fire_tests PRIVATE world_fire world)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(world_fire_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(world_fire_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(world_fire_tests PRIVATE test_main.cpp)
    target_compile_definitions(world_fire_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(world_fire_tests)

set_target_properties(
    world_fire_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/world")

add_test(NAME world_fire COMMAND world_fire_tests)
set_tests_properties(world_fire PROPERTIES TIMEOUT 120 LABELS "unit;world;perf")
