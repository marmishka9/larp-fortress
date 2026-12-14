# tests/sim/schedule — тесты задачи M5-SCHEDULE-01 (зона
# tests/sim/schedule/**).
#
# Цель sim_schedule_tests собирается отдельно и регистрируется в CTest как
# `schedule`, чтобы `ctest -R schedule` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_schedule_tests
    test_blocks.cpp
    test_shifts.cpp
    test_assign.cpp
    test_perf.cpp)

# Заголовок зоны (schedule_types.hpp) уже PUBLIC у sim_schedule, но перечислим
# путь явно: тест не должен зависеть от транзитивных include-путей.
target_include_directories(
    sim_schedule_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/sim/schedule")

target_link_libraries(sim_schedule_tests PRIVATE sim_schedule)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_schedule_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_schedule_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_schedule_tests PRIVATE test_main.cpp)
    target_include_directories(sim_schedule_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_schedule_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_schedule_tests)

set_target_properties(
    sim_schedule_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME schedule COMMAND sim_schedule_tests)
set_tests_properties(schedule PROPERTIES TIMEOUT 180 LABELS "unit;sim;perf")
