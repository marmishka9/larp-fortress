# tests/worldgen/site — тесты задачи M3-GEN-01
# (зона tests/worldgen/site/**).
#
# Цель worldgen_site_tests собирается отдельно и регистрируется в CTest как
# `worldgen_site`, чтобы `ctest -R worldgen_site` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(worldgen_site_tests test_site_generator.cpp)

target_include_directories(
    worldgen_site_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/worldgen/site")

target_link_libraries(worldgen_site_tests PRIVATE worldgen_site)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(worldgen_site_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(worldgen_site_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(worldgen_site_tests PRIVATE test_main.cpp)
    target_include_directories(worldgen_site_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(worldgen_site_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(worldgen_site_tests)

set_target_properties(
    worldgen_site_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME worldgen_site COMMAND worldgen_site_tests)
set_tests_properties(worldgen_site PROPERTIES TIMEOUT 120 LABELS "unit;worldgen")
