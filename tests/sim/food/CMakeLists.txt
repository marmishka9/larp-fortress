# tests/sim/food — тесты задач M5-FOOD-01, M28-FOOD-02 и M43-FOOD-03 (зона
# tests/sim/food/**).
#
# Цель sim_food_tests собирается отдельно и регистрируется в CTest как `food`,
# чтобы `ctest -R food` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_food_tests test_food.cpp test_food_perf.cpp test_crop.cpp test_spoil.cpp
                            test_spoil_perf.cpp)

# Заголовки зоны (food.hpp, crop.hpp) — публичный у sim_food; путь перечислен
# явно, чтобы тест не зависел от транзитивных include-путей.
target_include_directories(
    sim_food_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/sim/food")

target_link_libraries(sim_food_tests PRIVATE sim_food)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_food_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_food_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_food_tests PRIVATE test_main.cpp)
    target_include_directories(sim_food_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_food_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_food_tests)

set_target_properties(
    sim_food_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME food COMMAND sim_food_tests)
set_tests_properties(food PROPERTIES TIMEOUT 180 LABELS "unit;sim;perf")
