# tests/combat/hostile_ai — тесты задачи M9-HOSTILE-AI-01
# (зона tests/combat/hostile_ai/**).
#
# Цель combat_hostile_ai_tests собирается отдельно и регистрируется в CTest
# как `combat_hostile_ai`, чтобы `ctest -R combat_hostile_ai` запускал именно
# эту зону. tests/CMakeLists.txt подключает этот файл автоматически через glob
# `tests/*/*/CMakeLists.txt`; общий файл не трогается.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(combat_hostile_ai_tests
    test_facility_ai.cpp
    test_facility_ai_tactics.cpp
    test_facility_ai_perf.cpp)

# facility_ai.hpp — публичный заголовок подзоны; он не входит в
# include/contracts, поэтому путь добавляется явно.
target_include_directories(
    combat_hostile_ai_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/combat/hostile_ai"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(combat_hostile_ai_tests PRIVATE combat_hostile_ai)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(combat_hostile_ai_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(combat_hostile_ai_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(combat_hostile_ai_tests PRIVATE test_main.cpp)
    target_compile_definitions(combat_hostile_ai_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(combat_hostile_ai_tests)

set_target_properties(
    combat_hostile_ai_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME combat_hostile_ai COMMAND combat_hostile_ai_tests)
set_tests_properties(combat_hostile_ai PROPERTIES TIMEOUT 180 LABELS "unit;combat")
