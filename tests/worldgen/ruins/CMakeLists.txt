# tests/worldgen/ruins — тесты задачи M9-RUINS-01
# (зона tests/worldgen/ruins/**).
#
# Цель worldgen_ruins_tests собирается отдельно и регистрируется в CTest как
# `worldgen_ruins`, чтобы `ctest -R worldgen_ruins` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp). Тесты
# используют SiteGenerator, чтобы подготовить участок перед вырезанием руин.

add_executable(worldgen_ruins_tests test_ruins_generator.cpp)

target_include_directories(
    worldgen_ruins_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/worldgen/ruins"
            "${PROJECT_SOURCE_DIR}/src/worldgen/site")

target_link_libraries(worldgen_ruins_tests PRIVATE worldgen_ruins)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(worldgen_ruins_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(worldgen_ruins_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(worldgen_ruins_tests PRIVATE test_main.cpp)
    target_include_directories(worldgen_ruins_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(worldgen_ruins_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(worldgen_ruins_tests)

set_target_properties(
    worldgen_ruins_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME worldgen_ruins COMMAND worldgen_ruins_tests)
set_tests_properties(worldgen_ruins PROPERTIES TIMEOUT 180 LABELS "unit;worldgen")
