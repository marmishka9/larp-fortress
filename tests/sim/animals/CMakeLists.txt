# tests/sim/animals — тесты задачи M31-ANIMALS-01 (зона tests/sim/animals/**).
#
# Цель sim_animals_tests собирается отдельно и регистрируется в CTest как
# `animals`, чтобы `ctest -R animals` запускал именно эту зону. Фреймворк
# выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии, иначе
# встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_animals_tests test_animals.cpp)

# src/sim/animals — приватный заголовок зоны; он не входит в
# include/contracts/**, поэтому путь добавляется явно.
target_include_directories(
    sim_animals_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/animals")

target_link_libraries(sim_animals_tests PRIVATE sim_animals)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_animals_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_animals_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_animals_tests PRIVATE test_main.cpp)
    target_include_directories(sim_animals_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_animals_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_animals_tests)

set_target_properties(
    sim_animals_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME animals COMMAND sim_animals_tests)
set_tests_properties(animals PROPERTIES TIMEOUT 120 LABELS "unit;sim;perf")
