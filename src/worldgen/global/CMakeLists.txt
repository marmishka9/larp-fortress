# Цель «глобальная карта» (M3-GLOBAL-01).
#
# Зона файла: src/worldgen/global/** (AGENTS.md §2). Подключается автоматически
# через neon_add_module_subdirs() из src/worldgen/CMakeLists.txt.
#
# Собирать: cmake --build build/tasks/M3-GLOBAL-01 --target worldgen_global
# Зависимости: только include/contracts/** и neon_deps (EnTT). Сторонних
# библиотек нет: шум/реки/дороги реализованы в самом модуле.

add_library(worldgen_global STATIC world_generator.cpp)

target_include_directories(
    worldgen_global
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts"
            "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(worldgen_global PUBLIC neon_deps)

neon_set_warnings(worldgen_global)

set_target_properties(worldgen_global PROPERTIES FOLDER "modules")
