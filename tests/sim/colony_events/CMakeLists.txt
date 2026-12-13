# tests/sim/colony_events — тесты задачи M8-EVENTS-01.
# Зона: tests/sim/colony_events/** (AGENTS.md §2).
#
# Цель sim_colony_events_tests собирается отдельно и регистрируется в CTest как
# `colony_events`, поэтому проверка задачи — `ctest -R colony_events`.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# Перф-проверка «10k решений < 5 мс Debug» живёт в том же исполняемом файле
# отдельным TEST_CASE: она не требует отдельного main и работает при обоих
# фреймворках.

add_executable(sim_colony_events_tests test_colony_events.cpp)

# colony_events.hpp уже PUBLIC у sim_colony_events, но путь перечислен явно:
# тест не должен зависеть от транзитивных include-путей.
target_include_directories(
    sim_colony_events_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/colony_events")

target_link_libraries(sim_colony_events_tests PRIVATE sim_colony_events)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_colony_events_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_colony_events_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_colony_events_tests PRIVATE test_main.cpp)
    target_include_directories(sim_colony_events_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_colony_events_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_colony_events_tests)

set_target_properties(
    sim_colony_events_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME colony_events COMMAND sim_colony_events_tests)
set_tests_properties(colony_events PROPERTIES TIMEOUT 120 LABELS "unit;sim;perf")
