# Цель субмодуля «world_path» (M4-PATH-01, кэш и регионы — M4-PATH-02):
# поиск пути, admission control, LRU-кэш путей и иерархический коридор.
#
# Зона файла: src/world/path/** (AGENTS.md §2). Собирать:
#   bash scripts/configure-task.sh M4-PATH-02
#   cmake --build build/tasks/M4-PATH-02 --target world_path
# Родительский src/world/CMakeLists.txt подключает подкаталог через
# neon_add_module_subdirs() и линкует цель в `world` — общий файл не трогается.
#
# `world` нужен для World/Chunk (хранение тайлов), `core` — для Tick и базовых
# контрактных типов. Обе связи PRIVATE: наружу модуль отдаёт только
# path_service.hpp поверх include/contracts/world.hpp.

add_library(world_path STATIC
    path_search.cpp
    path_service.cpp
    macro_router.cpp
    region_router.cpp
    path_cache.cpp)

target_include_directories(
    world_path
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(world_path PRIVATE core)

neon_set_warnings(world_path)

set_target_properties(world_path PROPERTIES FOLDER "modules/world")
