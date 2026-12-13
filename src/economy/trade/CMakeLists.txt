# Цель economy_trade (M8-TRADE-01, расширена M8-TRADE-02 и M8-TRADE-03):
# караваны, маршруты/ETA, жизненный цикл прибытия, опоздание/цены, охрана,
# контракты, репутация, граф торговых постов и расписание прибытий.
# Оценка груза — через PriceSource-колбэк (без include market.hpp).
#
# Зона файла: src/economy/trade/** (AGENTS.md §2). src/economy/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# economy_trade в модуль economy, поэтому цель собирается отдельно и не трогает
# src/economy/economy.cpp.
#
# Собирать: cmake --build build/tasks/M8-TRADE-01 --target economy_trade
# Тест:     ctest --test-dir build/tasks/M8-TRADE-01 -R economy_trade
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
#
# Задача просит линковать `economy core data`. По правилу
# cmake/NeonDepthsModule.cmake подцель модуля НЕ линкует родительский модуль
# (получился бы цикл economy -> economy_trade -> economy), поэтому `economy`
# заменён на `core data`: именно они дают Tick/Vec3i/Rng и
# DefId/ItemStack/ContractKind, а модуль economy агрегирует эту цель. То же
# решение принято в M8-MARKET-01, M6-BELT-01 и M6-MACHINES-01.

add_library(economy_trade STATIC trade.cpp)

target_include_directories(
    economy_trade
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(economy_trade PUBLIC core data neon_deps)

neon_set_warnings(economy_trade)

set_target_properties(economy_trade PROPERTIES FOLDER "modules/economy")
