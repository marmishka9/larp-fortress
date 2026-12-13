# Цель industry_items (M6-ITEMS-01): ItemStack-операции, качество, износ и
# порча органики.
#
# Зона файла: src/industry/items/** (AGENTS.md §2). src/industry/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# industry_items в модуль industry, поэтому отдельная цель собирает зону, не
# трогая src/industry/industry.cpp.
#
# Собирать: cmake --build build/tasks/M6-ITEMS-01 --target industry_items
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
#
# `industry` в target_link_libraries НЕ линкуем: подцель модуля не должна
# ссылаться на родительский агрегат (цикл), см. cmake/NeonDepthsModule.cmake.
# Нужны только типы контрактов (DefId/ItemStack/ItemDef) и core для единиц
# температуры.

add_library(industry_items STATIC items.cpp)

target_include_directories(
    industry_items
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(industry_items PUBLIC core data neon_deps)

neon_set_warnings(industry_items)

set_target_properties(industry_items PROPERTIES FOLDER "modules/industry")
