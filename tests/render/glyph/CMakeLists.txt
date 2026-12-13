# tests/render/glyph — тесты задачи M3-RENDER-01 (зона tests/render/glyph/**).
#
# Цель render_glyph_tests собирается отдельно и регистрируется в CTest как
# `render_glyph`, чтобы `ctest -R render_glyph` запускал именно эту зону.
# Каркас tests/CMakeLists.txt подключает `tests/*/*/CMakeLists.txt`
# автоматически, поэтому этот файл не требует правок общего CMake.
#
# `render_glyph` — субмодуль render; он линкует `world` и `core`.

add_executable(render_glyph_tests test_glyph_renderer.cpp test_palette.cpp)

target_include_directories(
    render_glyph_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/render/glyph")

target_link_libraries(render_glyph_tests PRIVATE render_glyph)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(render_glyph_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(render_glyph_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(render_glyph_tests PRIVATE test_main.cpp)
    target_include_directories(render_glyph_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(render_glyph_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(render_glyph_tests)

set_target_properties(
    render_glyph_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME render_glyph COMMAND render_glyph_tests)
set_tests_properties(render_glyph PROPERTIES TIMEOUT 120 LABELS "unit;render")
