# tests/sim/skills — тесты задачи M5-SKILLS-01 (зона tests/sim/skills/**).
#
# Цель sim_skills_tests собирается отдельно и регистрируется в CTest как
# `sim_skills`, чтобы `ctest -R sim_skills` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_skills_tests test_skills.cpp)

# src/sim/skills — приватный заголовок зоны (skills.hpp не входит в
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(sim_skills_tests PRIVATE "${PROJECT_SOURCE_DIR}/include"
                                                    "${PROJECT_SOURCE_DIR}/src/sim/skills")

target_link_libraries(sim_skills_tests PRIVATE sim_skills)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_skills_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_skills_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_skills_tests PRIVATE test_main.cpp)
    target_include_directories(sim_skills_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_skills_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_skills_tests)

set_target_properties(
    sim_skills_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME sim_skills COMMAND sim_skills_tests)
set_tests_properties(sim_skills PROPERTIES TIMEOUT 120 LABELS "unit;sim")
