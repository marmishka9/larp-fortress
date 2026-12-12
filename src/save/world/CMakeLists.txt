# Цель субмодуля «save_world» (M3-SAVE-01): сериализация мира в сейв.
#
# Зона файла: src/save/world/** (AGENTS.md §2). Собирать:
#   cmake --build build/tasks/M3-SAVE-01 --target save_world
# Родительский src/save/CMakeLists.txt подключает подкаталог через
# neon_add_module_subdirs() и линкует цель в `save` — общий файл не трогается.
#
# Зависимости — только публичные контракты: Archive (core) и World/Chunk
# (world); внутренние заголовки src/world/** не используются.
# Каталог заголовков сделан PUBLIC, чтобы тесты зоны подключали
# "world_serializer.hpp" через цель, а не через путь.

add_library(save_world STATIC world_serializer.cpp)

target_include_directories(
    save_world
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(save_world PUBLIC world core neon_deps)

neon_set_warnings(save_world)

set_target_properties(save_world PROPERTIES FOLDER "modules/save")
