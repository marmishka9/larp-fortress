# tests/world/radiation — тесты радиации, заражения и доз (M9-RADIATION-01/02).
#
# Зона: tests/world/radiation/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# `world_radiation` линкуется явно, `world` — для символов World::at/in_bounds
# (world агрегирует world_radiation, поэтому обе цели идут рядом; world_radiation
# первой, чтобы её ссылки на World резолвились из libworld).
#
# Собирать: cmake --build build/tasks/M9-RADIATION-02 --target world_radiation_tests
# Тест:     ctest --test-dir build/tasks/M9-RADIATION-02 -R radiation

add_executable(world_radiation_tests test_radiation.cpp test_radiation_dose.cpp)

target_include_directories(
    world_radiation_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/world/radiation"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(world_radiation_tests PRIVATE world_radiation world)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(world_radiation_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(world_radiation_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(world_radiation_tests PRIVATE test_main.cpp)
    target_compile_definitions(world_radiation_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(world_radiation_tests)

set_target_properties(
    world_radiation_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/world")

add_test(NAME world_radiation COMMAND world_radiation_tests)
set_tests_properties(world_radiation PROPERTIES TIMEOUT 120 LABELS "unit;world;perf")
