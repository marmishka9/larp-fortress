# Цель субмодуля «world_tile» (M3-TILE-01): хранение чанков и тайлов.
#
# Зона файла: src/world/tile/** (AGENTS.md §2). Собирать:
#   cmake --build build/tasks/M3-TILE-01 --target world_tile
# Родительский src/world/CMakeLists.txt подключает подкаталог через
# neon_add_module_subdirs() и линкует цель в `world` — общий файл не трогается.
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).

add_library(world_tile STATIC tile_grid.cpp)

target_include_directories(
    world_tile
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(world_tile PUBLIC neon_deps)

neon_set_warnings(world_tile)

set_target_properties(world_tile PROPERTIES FOLDER "modules/world")
