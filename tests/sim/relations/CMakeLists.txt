# tests/sim/relations/CMakeLists.txt — тесты задачи M5-REL-01
# (зона tests/sim/relations/**).
#
# Цель sim_relations_tests собирается отдельно и регистрируется в CTest как
# `sim_relations`, чтобы `ctest -R sim_relations` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_relations_tests
               test_relationship_graph.cpp
               test_relation_memory.cpp
               test_social_tick.cpp)

# src/sim/relations — приватный заголовок зоны; он не входит в
# include/contracts/**, поэтому путь добавляется явно.
target_include_directories(
    sim_relations_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/relations")

target_link_libraries(sim_relations_tests PRIVATE sim_relations)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_relations_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_relations_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_relations_tests PRIVATE test_main.cpp)
    target_include_directories(sim_relations_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_relations_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_relations_tests)

set_target_properties(
    sim_relations_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME sim_relations COMMAND sim_relations_tests)
set_tests_properties(sim_relations PROPERTIES TIMEOUT 120 LABELS "unit;sim")
