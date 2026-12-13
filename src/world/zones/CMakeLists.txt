# Цель world_zones (M4-ZONES-01): складские зоны, фильтры и выбор лучшей зоны.
#
# Зона файла: src/world/zones/** (AGENTS.md §2). Родительский
# src/world/CMakeLists.txt подключает подкаталог через neon_add_module_subdirs()
# и линкует цель в `world`, поэтому общий файл не трогается.
#
# Зависимости: core (DefId/TagId/Vec3i) и neon_deps (EnTT приходит через
# contracts/core.hpp). Реестр тегов (data Registry) зоне не нужен: теги
# передаются в ZoneItem как span<const TagId>. `world` не линкуем — он
# агрегирует world_zones, обратная ссылка дала бы цикл; тест линкует
# `world_zones world`.
#
# Собирать: cmake --build build/tasks/M4-ZONES-01 --target world_zones

add_library(world_zones STATIC stockpile_zone.cpp)

target_include_directories(
    world_zones
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(world_zones PUBLIC core neon_deps)

neon_set_warnings(world_zones)

set_target_properties(world_zones PROPERTIES FOLDER "modules/world")
