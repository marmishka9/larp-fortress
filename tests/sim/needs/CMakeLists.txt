# tests/sim/needs — тесты задач M5-NEEDS-01/02 (зона tests/sim/needs/**).
#
# Цель sim_needs_tests собирается отдельно и регистрируется в CTest как
# `sim_needs`, чтобы `ctest -R needs` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_needs_tests
    test_needs.cpp
    test_mood.cpp
    test_need_effects.cpp
    test_need_effects_perf.cpp
    test_perf.cpp)

# Заголовки zone (needs.hpp, mood.hpp) уже PUBLIC у sim_needs, но перечислим
# их явно: тест не должен зависеть от транзитивных include-путей.
target_include_directories(
    sim_needs_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/needs"
            "${PROJECT_SOURCE_DIR}/src/sim/mood")

target_link_libraries(sim_needs_tests PRIVATE sim_needs)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_needs_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_needs_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_needs_tests PRIVATE test_main.cpp)
    target_include_directories(sim_needs_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_needs_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_needs_tests)

set_target_properties(
    sim_needs_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME sim_needs COMMAND sim_needs_tests)
set_tests_properties(sim_needs PROPERTIES TIMEOUT 180 LABELS "unit;sim;perf")
