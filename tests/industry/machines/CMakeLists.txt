# tests/industry/machines — тесты задачи M6-MACHINES-01 (зона tests/industry/machines/**).
#
# Цель industry_machines_tests собирается отдельно и регистрируется в CTest как
# `industry_machines`, чтобы `ctest -R industry_machines` запускал именно эту
# зону. Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при
# наличии, иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# Собирать: cmake --build build/tasks/M6-MACHINES-01 --target industry_machines_tests
# Тест:     ctest --test-dir build/tasks/M6-MACHINES-01 -R industry_machines

add_executable(industry_machines_tests test_machines.cpp)

# machines.hpp — приватный заголовок зоны (публичный API — только
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    industry_machines_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/industry/machines"
            "${PROJECT_SOURCE_DIR}/tests/integration")

# core/data/neon_deps приходят транзитивно из industry_machines.
target_link_libraries(industry_machines_tests PRIVATE industry_machines)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(industry_machines_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(industry_machines_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(industry_machines_tests PRIVATE test_main.cpp)
    target_compile_definitions(industry_machines_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(industry_machines_tests)

set_target_properties(
    industry_machines_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/industry")

add_test(NAME industry_machines COMMAND industry_machines_tests)
set_tests_properties(industry_machines PROPERTIES TIMEOUT 120 LABELS "unit;industry")
