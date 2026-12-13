# tests/combat/melee — тесты задачи M7-MELEE-01 (зона
# tests/combat/melee/**).
#
# Цель combat_melee_tests собирается отдельно и регистрируется в CTest как
# `melee`, чтобы `ctest -R melee` запускал именно эту зону.
# tests/CMakeLists.txt подключает файл автоматически через glob
# `tests/*/*/CMakeLists.txt`; общий файл не трогается.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# tests/entities/body — чужая зона, но включение только читающее: тело
# собирается body_factory (entities_body). Своей копии фабрики зона не держит.

add_executable(combat_melee_tests
    test_melee.cpp
    test_melee_perf.cpp)

# melee.hpp — заголовок зоны; body_factory.hpp — чужой приватный заголовок,
# путь добавляется явно.
target_include_directories(
    combat_melee_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/combat/melee"
            "${PROJECT_SOURCE_DIR}/src/entities/body"
            "${PROJECT_SOURCE_DIR}/tests/integration")

# entities_body нужен для build_body; core/entities приходят из combat_melee и
# entities_body транзитивно.
target_link_libraries(combat_melee_tests PRIVATE combat_melee entities_body)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(combat_melee_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(combat_melee_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(combat_melee_tests PRIVATE test_main.cpp)
    target_compile_definitions(combat_melee_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(combat_melee_tests)

set_target_properties(
    combat_melee_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME melee COMMAND combat_melee_tests)
set_tests_properties(melee PROPERTIES TIMEOUT 180 LABELS "unit;combat")
