# tests/combat/damage — тесты задачи M7-DAMAGE-01 (зона
# tests/combat/damage/**).
#
# Цель combat_damage_tests собирается отдельно и регистрируется в CTest как
# `combat_damage`, чтобы `ctest -R combat_damage` запускал именно эту зону.
# tests/CMakeLists.txt подключает файл автоматически через glob
# `tests/*/*/CMakeLists.txt`; общий файл не трогается.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# tests/entities/body и tests/data/registry — чужие зоны, но включения только
# читающие: тело собирается body_factory (entities_body), материал с нужной
# hardness — RegistryStore (data). Своих копий этих фабрик зона не держит.

add_executable(combat_damage_tests
    test_damage.cpp
    test_damage_perf.cpp)

# armor.hpp/damage_system.hpp — заголовки зоны; body_factory.hpp и
# registry_store.hpp — чужие приватные заголовки, пути добавляются явно.
target_include_directories(
    combat_damage_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/combat/damage"
            "${PROJECT_SOURCE_DIR}/src/entities/body"
            "${PROJECT_SOURCE_DIR}/src/data/registry"
            "${PROJECT_SOURCE_DIR}/tests/integration")

# entities_body/data приходят транзитивно из combat_damage; дублировать их в
# link line не нужно (ld иначе предупреждает о duplicate libraries).
target_link_libraries(combat_damage_tests PRIVATE combat_damage)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(combat_damage_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(combat_damage_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(combat_damage_tests PRIVATE test_main.cpp)
    target_compile_definitions(combat_damage_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(combat_damage_tests)

set_target_properties(
    combat_damage_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME combat_damage COMMAND combat_damage_tests)
set_tests_properties(combat_damage PROPERTIES TIMEOUT 180 LABELS "unit;combat")
