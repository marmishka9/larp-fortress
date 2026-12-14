# tests/sim/mood — тесты задачи M5-MOOD-02 (зона tests/sim/mood/**).
#
# Цель sim_mood_tests собирается отдельно и регистрируется в CTest как
# `sim_mood`, чтобы `ctest -R mood` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# sim_needs линкуется ради ThoughtBuffer::push/tick_mood (реализация mood.cpp
# живёт в цели M5-NEEDS-01), сам sim_mood — ради функций срывов и операций над
# мыслями (M30-MOOD-02: decay_thoughts/dominant_thought/summarize).

add_executable(sim_mood_tests test_breaks.cpp test_perf.cpp test_thoughts.cpp)

target_include_directories(
    sim_mood_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/mood"
            "${PROJECT_SOURCE_DIR}/src/sim/needs")

target_link_libraries(sim_mood_tests PRIVATE sim_mood sim_needs)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_mood_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_mood_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_mood_tests PRIVATE test_main.cpp)
    target_include_directories(sim_mood_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_mood_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_mood_tests)

set_target_properties(
    sim_mood_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME sim_mood COMMAND sim_mood_tests)
set_tests_properties(sim_mood PROPERTIES TIMEOUT 180 LABELS "unit;sim;perf")
