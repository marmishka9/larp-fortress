# tests/sim/work — тесты задачи M4-WORK-01 (зона tests/sim/work/**).
#
# Цель sim_work_tests собирается отдельно и регистрируется в CTest как
# `sim_work`, чтобы `ctest -R sim_work` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_work_tests
    test_work.cpp
    test_haul.cpp
    test_farm.cpp
    test_stuck.cpp
    test_perf.cpp)

# Заголовки зоны (work_types/work_system/haul_system/construction/stockpile)
# уже PUBLIC у sim_work, но перечислим их явно: тест не должен зависеть от
# транзитивных include-путей.
target_include_directories(
    sim_work_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/work")

target_link_libraries(sim_work_tests PRIVATE sim_work)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_work_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_work_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_work_tests PRIVATE test_main.cpp)
    target_include_directories(sim_work_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_work_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_work_tests)

set_target_properties(
    sim_work_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME sim_work COMMAND sim_work_tests)
set_tests_properties(sim_work PROPERTIES TIMEOUT 180 LABELS "unit;sim;perf")
