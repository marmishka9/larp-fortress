# Цель economy_market (M8-MARKET-01): рынок, цены, supply/demand и контракты.
#
# Зона файла: src/economy/market/** (AGENTS.md §2). src/economy/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# economy_market в модуль economy, поэтому цель собирается отдельно и не
# трогает src/economy/economy.cpp.
#
# Собирать: cmake --build build/tasks/M8-MARKET-01 --target economy_market
# Тест:     ctest --test-dir build/tasks/M8-MARKET-01 -R economy_market
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
#
# Задача просит линковать `economy core data`. По правилу
# cmake/NeonDepthsModule.cmake подцель модуля НЕ линкует родительский модуль
# (получился бы цикл economy -> economy_market -> economy), поэтому `economy`
# заменён на `core data`: именно они дают DefId/FactionId/Tick и
# ItemStack/ContractKind, а модуль economy агрегирует эту цель. Такое же
# решение принято в M6-BELT-01 и M6-MACHINES-01.

add_library(economy_market STATIC market.cpp contract_system.cpp)

target_include_directories(
    economy_market
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(economy_market PUBLIC core data neon_deps)

neon_set_warnings(economy_market)

set_target_properties(economy_market PROPERTIES FOLDER "modules/economy")
