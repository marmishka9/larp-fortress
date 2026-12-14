# tests/sim/memorial/CMakeLists.txt — тесты задач M5-MEMORIAL-01 и M30-MEM-02
# (зона tests/sim/memorial/**).
#
# Цель sim_memorial_tests собирается отдельно и регистрируется в CTest как
# `memorial`, чтобы `ctest -R memorial` запускал именно эту зону. Фреймворк
# выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии, иначе
# встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_memorial_tests
               test_memorial.cpp
               test_memorial_perf.cpp
               test_memorial_queries.cpp
               test_memorial_queries_perf.cpp)

# src/sim/memorial — приватный заголовок зоны; он не входит в
# include/contracts/**, поэтому путь добавляется явно.
target_include_directories(
    sim_memorial_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/memorial")

target_link_libraries(sim_memorial_tests PRIVATE sim_memorial)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_memorial_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_memorial_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_memorial_tests PRIVATE test_main.cpp)
    target_include_directories(sim_memorial_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_memorial_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_memorial_tests)

set_target_properties(
    sim_memorial_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME memorial COMMAND sim_memorial_tests)
set_tests_properties(memorial PROPERTIES TIMEOUT 120 LABELS "unit;sim;perf")
