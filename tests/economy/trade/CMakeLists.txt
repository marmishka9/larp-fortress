# tests/economy/trade — тесты задач M8-TRADE-01..03.
# Зона: tests/economy/trade/**.
#
# Цель economy_trade_tests собирается отдельно и регистрируется в CTest как
# `economy_trade` (regex `trade` покрывает её). Дополнительная цель `trade_tests`
# — совместимый алиас для проверок задачи M8-TRADE-02. Перф-тест вынесен в
# отдельный исполняемый файл `trade_perf`, CTest-имя `trade_perf`.
# M8-TRADE-03 добавил test_trade_graph.cpp (граф, расписание, переназначение
# ETA) и второй сценарий перф-теста (1000 караванов по графу, 2 мс/день).
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(economy_trade_tests test_trade.cpp test_trade_graph.cpp test_trade_offers.cpp)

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

# Имя `trade` из задачи M8-TRADE-02; `economy_trade` оставлен для совместимости
# с M8-TRADE-01. Оба имени указывают на один и тот же executable.
add_test(NAME trade COMMAND economy_trade_tests)
set_tests_properties(trade PROPERTIES TIMEOUT 120 LABELS "unit;economy")

# Совместимый алиас: `cmake --build <build> --target trade_tests`.
add_custom_target(trade_tests DEPENDS economy_trade_tests)
set_target_properties(trade_tests PROPERTIES FOLDER "tests")

# --- перф-тест M8-TRADE-02 ------------------------------------------------
# 1000 караванов, p95 дневного тика <= 0.2 мс в Debug. Отдельный main без
# Catch2, чтобы бюджет проверялся и при fallback-раннере.
add_executable(trade_perf trade_perf.cpp)

target_include_directories(
    trade_perf PRIVATE "${PROJECT_SOURCE_DIR}/include"
                       "${PROJECT_SOURCE_DIR}/src/economy/trade")

target_link_libraries(trade_perf PRIVATE economy_trade)

neon_set_warnings(trade_perf)

set_target_properties(
    trade_perf
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME trade_perf COMMAND trade_perf)
set_tests_properties(trade_perf PROPERTIES TIMEOUT 120 LABELS "bench;economy")

# --- единый вход задачи M46-ECON-01 ---------------------------------------
# Проверка задачи собирает `--target economy economy_tests`. Цели economy_tests
# раньше не было; алиас объявлен здесь, потому что каталог trade подключается
# последним (factions, market, trade — порядок сортировки тестового каркаса),
# и все три тестовые цели к этому моменту уже существуют.
add_custom_target(economy_tests
                  DEPENDS economy_market_tests economy_trade_tests economy_factions_tests)
set_target_properties(economy_tests PROPERTIES FOLDER "tests/economy")
