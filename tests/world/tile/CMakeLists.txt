# tests/world/tile — тесты задач M3-TILE-01 и M3-CHUNK-02
# (зона tests/world/tile/**).
#
# Цель world_tile_tests собирается отдельно и регистрируется в CTest как
# `world_tile`, чтобы `ctest -R world_tile` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# `world` — модульная библиотека; она линкует `world_tile` через
# neon_add_module_subdirs(), поэтому тесту достаточно одной цели.

add_executable(world_tile_tests test_tile_grid.cpp test_chunk_residency.cpp)

target_include_directories(
    world_tile_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/world/tile")

target_link_libraries(world_tile_tests PRIVATE world)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(world_tile_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(world_tile_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(world_tile_tests PRIVATE test_main.cpp)
    target_include_directories(world_tile_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(world_tile_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(world_tile_tests)

set_target_properties(
    world_tile_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME world_tile COMMAND world_tile_tests)
set_tests_properties(world_tile PROPERTIES TIMEOUT 120 LABELS "unit;world")
