# tests/economy/market — тесты задач M8-MARKET-01/02 (зона tests/economy/market/**).
#
# Цель economy_market_tests собирается отдельно и регистрируется в CTest как
# `economy_market`, чтобы `ctest -R economy_market` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(economy_market_tests test_market.cpp test_market_elasticity.cpp
                                 test_market_history.cpp test_market_analytics.cpp)

# market.hpp / contract_system.hpp — приватные заголовки зоны (публичный API
# контракта — только include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    economy_market_tests PRIVATE "${PROJECT_SOURCE_DIR}/include"
                                 "${PROJECT_SOURCE_DIR}/src/economy/market")

target_link_libraries(economy_market_tests PRIVATE economy_market)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(economy_market_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(economy_market_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(economy_market_tests PRIVATE test_main.cpp)
    target_include_directories(economy_market_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(economy_market_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(economy_market_tests)

set_target_properties(
    economy_market_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME economy_market COMMAND economy_market_tests)
set_tests_properties(economy_market PROPERTIES TIMEOUT 120 LABELS "unit;economy")
