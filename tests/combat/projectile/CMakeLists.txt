# tests/combat/projectile — тесты задачи M7-BALLISTICS-01
# (зона tests/combat/projectile/**).
#
# Цель combat_projectile_tests собирается отдельно и регистрируется в CTest как
# `combat_projectile`, чтобы `ctest -R combat_projectile` запускал именно эту
# зону. Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при
# наличии, иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(combat_projectile_tests test_projectile.cpp)

# ballistics.hpp — приватный заголовок зоны (публичный API — только
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    combat_projectile_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/combat/projectile")

target_link_libraries(combat_projectile_tests PRIVATE combat_projectile)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(combat_projectile_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(combat_projectile_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(combat_projectile_tests PRIVATE test_main.cpp)
    target_include_directories(combat_projectile_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(combat_projectile_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(combat_projectile_tests)

set_target_properties(
    combat_projectile_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME combat_projectile COMMAND combat_projectile_tests)
set_tests_properties(combat_projectile PROPERTIES TIMEOUT 180 LABELS "unit;combat")
