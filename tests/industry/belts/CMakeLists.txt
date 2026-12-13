# tests/industry/belts — тесты задач M6-BELT-01 (ленты/вставки) и M6-BELT-02
# (маршруты: фильтры, приоритеты, split/merge). Зона: tests/industry/belts/**.
#
# Цель industry_belts_tests собирается отдельно и регистрируется в CTest как
# `industry_belts`, чтобы `ctest -R industry_belts` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(industry_belts_tests test_belts.cpp test_routing.cpp test_underground.cpp)

# belts.hpp — приватный заголовок зоны (публичный API контракта — только
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    industry_belts_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/industry/belts")

target_link_libraries(industry_belts_tests PRIVATE industry_belts)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(industry_belts_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(industry_belts_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(industry_belts_tests PRIVATE test_main.cpp)
    target_include_directories(industry_belts_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(industry_belts_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(industry_belts_tests)

set_target_properties(
    industry_belts_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME industry_belts COMMAND industry_belts_tests)
set_tests_properties(industry_belts PROPERTIES TIMEOUT 120 LABELS "unit;industry")
