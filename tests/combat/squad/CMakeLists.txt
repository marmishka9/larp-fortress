# tests/combat/squad — тесты задач M7-SQUAD-01/02 (зона tests/combat/squad/**).
#
# Цель combat_squad_tests собирается отдельно и регистрируется в CTest как
# `combat_squad`, чтобы `ctest -R combat_squad` запускал именно эту зону.
# tests/CMakeLists.txt подключает этот файл автоматически через glob
# `tests/*/*/CMakeLists.txt`; общий файл не трогается.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(combat_squad_tests
    test_squad.cpp
    test_squad_perf.cpp)

# squad.hpp — публичный заголовок подзоны; он не входит в Include/contracts,
# поэтому путь добавляется явно.
target_include_directories(
    combat_squad_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/combat/squad")

target_link_libraries(combat_squad_tests PRIVATE combat_squad)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(combat_squad_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(combat_squad_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(combat_squad_tests PRIVATE test_main.cpp)
    target_include_directories(combat_squad_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(combat_squad_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(combat_squad_tests)

set_target_properties(
    combat_squad_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME combat_squad COMMAND combat_squad_tests)
set_tests_properties(combat_squad PROPERTIES TIMEOUT 180 LABELS "unit;combat")
