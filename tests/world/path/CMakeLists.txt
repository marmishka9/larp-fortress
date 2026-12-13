# tests/world/path — тесты задач M4-PATH-01 и M4-PATH-02 (зона
# tests/world/path/**).
#
# Цель world_path_tests собирается отдельно и регистрируется в CTest как
# `world_path`, чтобы `ctest -R world_path` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# `world` — модульная библиотека; она линкует `world_path` через
# neon_add_module_subdirs(), поэтому тесту достаточно одной цели.

add_executable(world_path_tests test_path.cpp test_path_cache.cpp)

target_include_directories(
    world_path_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/world/path")

target_link_libraries(world_path_tests PRIVATE world)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(world_path_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(world_path_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(world_path_tests PRIVATE test_main.cpp)
    target_include_directories(world_path_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(world_path_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(world_path_tests)

set_target_properties(
    world_path_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME world_path COMMAND world_path_tests)
set_tests_properties(world_path PROPERTIES TIMEOUT 120 LABELS "unit;world")
