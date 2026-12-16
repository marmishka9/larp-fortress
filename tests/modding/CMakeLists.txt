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

add_executable(modding_tests hot_reload/test_hot_reload.cpp
                             example/test_example_mod.cpp
                             example/test_example_events.cpp)

target_include_directories(
    modding_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/modding/lua"
            "${PROJECT_SOURCE_DIR}/src/modding/mods"
            "${PROJECT_SOURCE_DIR}/src/data/registry"
            "${PROJECT_SOURCE_DIR}/src/data/tags")

# modding_lua даёт LuaModHost, modding_mods — ModLoader; RegistryStore/TagTable
# приходят транзитивно (modding_mods линкует data_registry/data_tags).
target_link_libraries(modding_tests PRIVATE modding_lua modding_mods)

# NEON_EXAMPLE_MOD_ROOT/NEON_EXAMPLE_EVENTS_ROOT/NEON_BASE_DATA_ROOT — примеры
# модов и база data/ для M29-MOD-02/M41-MODDING-03: тесты копируют примеры во
# временный каталог, репозиторий не меняя. NEON_MODS_FIXTURES_ROOT — fixture-
# моды (probe) для тестов example_*: проверки дефов не зависят от
# редактируемых mods/*. NEON_MODS_FIXTURES — исторический корень hot_reload/
# fixtures (для test_hot_reload.cpp), не путать с NEON_MODS_FIXTURES_ROOT.
target_compile_definitions(
    modding_tests
    PRIVATE NEON_MODS_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/hot_reload/fixtures"
            NEON_MODS_FIXTURES_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/mods/fixtures"
            NEON_EXAMPLE_MOD_ROOT="${PROJECT_SOURCE_DIR}/mods/example_crops"
            NEON_EXAMPLE_EVENTS_ROOT="${PROJECT_SOURCE_DIR}/mods/example_events"
            NEON_BASE_DATA_ROOT="${PROJECT_SOURCE_DIR}/data")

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

# ctest -R modding запускает три исполняемых файла зоны (hot_reload/lua/mods).
# Соседние CMakeLists подключаются после этого файла, поэтому зависимость
# отложена до конца tests/: сборка modding_tests оставляет набор запускаемым.
cmake_language(
    DEFER
    DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
    CALL add_dependencies modding_tests modding_lua_tests modding_mods_tests)
