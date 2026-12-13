# Цель economy_factions (M8-FACTIONS-02): фракции, отношения, дипломатия,
# влияние союзов/вражды на торговлю и рейды.
#
# Зона файла: src/economy/factions/** (AGENTS.md §2). src/economy/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# economy_factions в модуль economy, поэтому цель собирается отдельно и не
# трогает market/trade и src/economy/economy.cpp.
#
# Собирать: cmake --build build/tasks/M8-FACTIONS-02 --target economy_factions
# Тест:     ctest --test-dir build/tasks/M8-FACTIONS-02 -R factions
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
#
# Задача просит линковать `economy core data`. По правилу
# cmake/NeonDepthsModule.cmake подцель модуля НЕ линкует родительский модуль
# (получился бы цикл economy -> economy_factions -> economy), поэтому `economy`
# заменён на `core data`: они дают FactionId/Rng/DefId и FactionDef, а модуль
# economy агрегирует эту цель. То же решение принято в M8-MARKET-01.

add_library(economy_factions STATIC factions.cpp)

target_include_directories(
    economy_factions
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(economy_factions PUBLIC core data neon_deps)

neon_set_warnings(economy_factions)

set_target_properties(economy_factions PROPERTIES FOLDER "modules/economy")
