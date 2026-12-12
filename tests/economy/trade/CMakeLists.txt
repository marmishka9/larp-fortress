# tests/economy/trade — тесты задачи M8-TRADE-01 (зона tests/economy/trade/**).
#
# Цель economy_trade_tests собирается отдельно и регистрируется в CTest как
# `economy_trade`, чтобы `ctest -R economy_trade` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(economy_trade_tests test_trade.cpp)

# trade.hpp — приватный заголовок зоны (публичный API контракта — только
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    economy_trade_tests PRIVATE "${PROJECT_SOURCE_DIR}/include"
                                "${PROJECT_SOURCE_DIR}/src/economy/trade")

target_link_libraries(economy_trade_tests PRIVATE economy_trade)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(economy_trade_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(economy_trade_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(economy_trade_tests PRIVATE test_main.cpp)
    target_include_directories(economy_trade_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(economy_trade_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(economy_trade_tests)

set_target_properties(
    economy_trade_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME economy_trade COMMAND economy_trade_tests)
set_tests_properties(economy_trade PROPERTIES TIMEOUT 120 LABELS "unit;economy")
