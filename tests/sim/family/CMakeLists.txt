# tests/sim/family — тесты задачи M5-FAMILY-01 (зона tests/sim/family/**).
#
# Цель sim_family_tests собирается отдельно и регистрируется в CTest как
# `family`, чтобы `ctest -R family` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# sim_family уже PUBLIC-ит include-пути src/sim/relations и src/sim/skills
# (family.hpp включает их заголовки), но тесты перечисляют их явно: сборка не
# должна зависеть от транзитивных include-путей.

add_executable(sim_family_tests
    test_family.cpp
    test_family_adulthood.cpp
    test_family_life.cpp
    test_family_restore.cpp
    test_perf.cpp)

target_include_directories(
    sim_family_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/family"
            "${PROJECT_SOURCE_DIR}/src/sim/relations"
            "${PROJECT_SOURCE_DIR}/src/sim/skills")

target_link_libraries(sim_family_tests PRIVATE sim_family)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_family_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_family_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_family_tests PRIVATE test_main.cpp)
    target_include_directories(sim_family_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_family_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_family_tests)

set_target_properties(
    sim_family_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME family COMMAND sim_family_tests)
set_tests_properties(family PROPERTIES TIMEOUT 180 LABELS "unit;sim;perf")
