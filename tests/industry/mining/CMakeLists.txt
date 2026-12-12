# tests/industry/mining — тесты задачи M6-MINING-01 (автоматическая добыча).
#
# Зона: tests/industry/mining/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# Собирать: cmake --build build/tasks/M6-MINING-01 --target industry_mining_tests
# Тест:     ctest --test-dir build/tasks/M6-MINING-01 -R industry_mining

add_executable(industry_mining_tests test_mining.cpp)

# mining.hpp — приватный заголовок зоны (публичный API контракта — только
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    industry_mining_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/industry/mining"
            "${PROJECT_SOURCE_DIR}/tests/integration")

# world/core/data приходят транзитивно из industry_mining.
target_link_libraries(industry_mining_tests PRIVATE industry_mining)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(industry_mining_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(industry_mining_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(industry_mining_tests PRIVATE test_main.cpp)
    target_compile_definitions(industry_mining_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(industry_mining_tests)

set_target_properties(
    industry_mining_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/industry")

add_test(NAME industry_mining COMMAND industry_mining_tests)
set_tests_properties(industry_mining PROPERTIES TIMEOUT 120 LABELS "unit;industry")
