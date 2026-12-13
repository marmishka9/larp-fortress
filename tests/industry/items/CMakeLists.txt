# tests/industry/items — тесты задачи M6-ITEMS-01 (стеки, качество, износ,
# порча). Зона: tests/industry/items/** (AGENTS.md §2).
#
# Подключается автоматически из tests/CMakeLists.txt
# (GLOB tests/*/*/CMakeLists.txt), общий каркас не трогается. Фреймворк
# выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии, иначе
# встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# Собирать: cmake --build build/tasks/M6-ITEMS-01 --target industry_items_tests
# Тест:     ctest --test-dir build/tasks/M6-ITEMS-01 -R items

add_executable(industry_items_tests test_items.cpp)

# items.hpp — приватный заголовок зоны (публичный API контракта — только
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    industry_items_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/industry/items")

target_link_libraries(industry_items_tests PRIVATE industry_items)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(industry_items_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(industry_items_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(industry_items_tests PRIVATE test_main.cpp)
    target_include_directories(industry_items_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(industry_items_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(industry_items_tests)

set_target_properties(
    industry_items_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/industry")

add_test(NAME items COMMAND industry_items_tests)
set_tests_properties(items PROPERTIES TIMEOUT 120 LABELS "unit;industry")
