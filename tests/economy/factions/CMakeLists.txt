# tests/economy/factions — тесты задачи M8-FACTIONS-01 (зона
# tests/economy/factions/**).
#
# Цель economy_factions_tests собирается отдельно и регистрируется в CTest как
# `economy_factions`, чтобы `ctest -R economy_factions` запускал именно эту
# зону. Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при
# наличии, иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(economy_factions_tests test_factions.cpp)

# factions.hpp — приватный заголовок зоны (публичный API контракта — только
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    economy_factions_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/economy/factions"
            "${PROJECT_SOURCE_DIR}/tests/integration")

# core/data приходят транзитивно из economy_factions.
target_link_libraries(economy_factions_tests PRIVATE economy_factions)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(economy_factions_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(economy_factions_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(economy_factions_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(economy_factions_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(economy_factions_tests)

set_target_properties(
    economy_factions_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/economy")

add_test(NAME economy_factions COMMAND economy_factions_tests)
set_tests_properties(economy_factions PROPERTIES TIMEOUT 120 LABELS "unit;economy;perf")
