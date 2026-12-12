# tests/data/loc — тесты задачи M2-LOC-01 (зона tests/data/loc/**).
#
# Цель data_loc_tests собирается вместе с `data_loc` и регистрируется в CTest
# как `data_loc`, чтобы `ctest -R data_loc` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# NEON_PROJECT_SOURCE_DIR нужен тестам, чтобы находить locales/ и fixtures/
# относительно корня репозитория (ctest может запускаться из любого каталога).

add_executable(data_loc_tests test_locale_table.cpp)

target_include_directories(
    data_loc_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/data/loc")

target_link_libraries(data_loc_tests PRIVATE data_loc)

target_compile_definitions(data_loc_tests
                           PRIVATE NEON_PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(data_loc_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(data_loc_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(data_loc_tests PRIVATE test_main.cpp)
    target_include_directories(data_loc_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(data_loc_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(data_loc_tests)

set_target_properties(
    data_loc_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME data_loc COMMAND data_loc_tests)
set_tests_properties(data_loc PROPERTIES TIMEOUT 120 LABELS "unit;data")
