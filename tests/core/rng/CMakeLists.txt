# tests/core/rng — тесты задачи M1-RNG-01 (зона tests/core/rng/**).
#
# Цель core_rng_tests собирается отдельно и регистрируется в CTest как
# `core_rng`, чтобы `ctest -R core_rng` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(core_rng_tests test_rng.cpp test_rng_streams.cpp)

target_include_directories(
    core_rng_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/core/rng")

# core_rng — только генератор; Archive::bytes/string живут в цели `core`
# (src/core/core.cpp), поэтому тестам replay-сериализации нужен и она.
# `core` публично линкует `core_rng`, так что отдельная ссылка на него дала бы
# duplicate-library warning у линковщика.
target_link_libraries(core_rng_tests PRIVATE core)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(core_rng_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(core_rng_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(core_rng_tests PRIVATE test_main.cpp)
    target_include_directories(core_rng_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(core_rng_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(core_rng_tests)

set_target_properties(
    core_rng_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME core_rng COMMAND core_rng_tests)
set_tests_properties(core_rng PROPERTIES TIMEOUT 120 LABELS "unit;core")
