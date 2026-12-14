# tests/sim/culture/CMakeLists.txt — тесты задачи M31-CULTURE-01
# (зона tests/sim/culture/**).
#
# Цель sim_culture_tests собирается отдельно и регистрируется в CTest как
# `culture`, чтобы `ctest -R culture` запускал именно эту зону. Фреймворк
# выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии, иначе
# встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_culture_tests test_culture.cpp)

# src/sim/culture — приватный заголовок зоны; он не входит в
# include/contracts/**, поэтому путь добавляется явно.
target_include_directories(
    sim_culture_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/sim/culture")

target_link_libraries(sim_culture_tests PRIVATE sim_culture)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_culture_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_culture_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_culture_tests PRIVATE test_main.cpp)
    target_include_directories(sim_culture_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_culture_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_culture_tests)

set_target_properties(
    sim_culture_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME culture COMMAND sim_culture_tests)
set_tests_properties(culture PROPERTIES TIMEOUT 120 LABELS "unit;sim;perf")
