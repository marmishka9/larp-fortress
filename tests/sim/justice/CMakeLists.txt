# tests/sim/justice/CMakeLists.txt — тесты задачи M5-JUSTICE-01
# (зона tests/sim/justice/**).
#
# Цель sim_justice_tests собирается отдельно и регистрируется в CTest как
# `justice`, чтобы `ctest -R justice` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_justice_tests
               test_justice.cpp
               test_report.cpp
               test_murder.cpp
               test_theft.cpp
               test_perf.cpp
               test_restore.cpp)

# src/sim/justice — приватный заголовок зоны; он не входит в
# include/contracts/**, поэтому путь добавляется явно.
target_include_directories(
    sim_justice_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/justice")

target_link_libraries(sim_justice_tests PRIVATE sim_justice)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_justice_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_justice_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_justice_tests PRIVATE test_main.cpp)
    target_include_directories(sim_justice_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_justice_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_justice_tests)

set_target_properties(
    sim_justice_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME justice COMMAND sim_justice_tests)
set_tests_properties(justice PROPERTIES TIMEOUT 120 LABELS "unit;sim")
