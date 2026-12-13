# tests/modding — тесты hot reload Lua и read-only API дефов (M10-MOD-03).
#
# Зона: tests/modding/** (AGENTS.md §2). Файл подключается автоматически через
# tests/CMakeLists.txt (GLOB tests/*/CMakeLists.txt); корневой CMake и
# tests/CMakeLists.txt не трогаются.
#
# Цель называется modding_tests (одна на задачу): ctest -R modding запускает её
# вместе с modding_lua и modding_mods.
#
# Собирать: cmake --build build/tasks/M10-MOD-03 --target modding modding_tests -j
# Тест:     ctest --test-dir build/tasks/M10-MOD-03 -R modding --output-on-failure

add_executable(modding_tests hot_reload/test_hot_reload.cpp)

target_include_directories(
    modding_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/modding/lua"
            "${PROJECT_SOURCE_DIR}/src/data/registry")

# modding_lua даёт LuaModHost, data_registry — RegistryStore для дефов.
target_link_libraries(modding_tests PRIVATE modding_lua data_registry)

target_compile_definitions(
    modding_tests
    PRIVATE NEON_MODS_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/hot_reload/fixtures")

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(modding_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(modding_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(modding_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_include_directories(modding_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(modding_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(modding_tests)

set_target_properties(
    modding_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/modding")

add_test(NAME modding_hot_reload COMMAND modding_tests)
set_tests_properties(modding_hot_reload PROPERTIES TIMEOUT 120 LABELS "unit;modding")
