# tests/worldgen/global — тесты задачи M3-GLOBAL-01
# (зона tests/worldgen/global/**).
#
# Цель worldgen_global_tests собирается с worldgen_global и регистрируется в
# CTest как `worldgen_global`, чтобы `ctest -R worldgen_global` запускал именно
# эту зону. Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при
# наличии, иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(worldgen_global_tests test_world_generator.cpp)

target_include_directories(
    worldgen_global_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/worldgen/global")

target_link_libraries(worldgen_global_tests PRIVATE worldgen_global)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(worldgen_global_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(worldgen_global_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(worldgen_global_tests PRIVATE test_main.cpp)
    target_include_directories(worldgen_global_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(worldgen_global_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(worldgen_global_tests)

set_target_properties(
    worldgen_global_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME worldgen_global COMMAND worldgen_global_tests)
set_tests_properties(worldgen_global PROPERTIES TIMEOUT 180 LABELS "unit;worldgen")
