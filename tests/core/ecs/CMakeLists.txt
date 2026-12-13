# tests/core/ecs — тесты обёртки ECS, горячих пулов, view/group (M1-ECS-01/02).
#
# Зона: tests/core/ecs/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Выбор Catch2 / mini-раннер наследуется переменной
# NEON_TESTS_USE_CATCH2 из tests/CMakeLists.txt.
#
# Собирать: cmake --build build/tasks/M1-ECS-02 --target core_ecs_tests
# Тест:     ctest --test-dir build/tasks/M1-ECS-02 -R ecs

add_executable(core_ecs_tests test_ecs.cpp test_views.cpp)

# src/core/ecs — заголовок своей зоны; tests/integration — fallback mini_test.hpp.
target_include_directories(
    core_ecs_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/core/ecs"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(core_ecs_tests PRIVATE core_ecs)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(core_ecs_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(core_ecs_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(core_ecs_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(core_ecs_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(core_ecs_tests)

set_target_properties(
    core_ecs_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME core_ecs COMMAND core_ecs_tests)
set_tests_properties(core_ecs PROPERTIES TIMEOUT 120 LABELS "unit;core")
