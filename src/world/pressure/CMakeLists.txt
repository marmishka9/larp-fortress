# Цель world_pressure (M9-PRESSURE-01, расширение M9-PRESSURE-02): клеточные
# жидкости, давление, двери, пробоины и утечки мира.
#
# Зона файла: src/world/pressure/** (AGENTS.md §2). Родительский
# src/world/CMakeLists.txt подключает подкаталог через neon_add_module_subdirs()
# и линкует цель в `world`, поэтому общий файл не трогается.
#
# Зависимости: core (Vec3i/DefId), data (контракт данных; сейчас реестр не
# нужен — FluidId берётся прямо из Tile::liquid) и EnTT через neon_deps.
# `world` в target_link_libraries НЕ линкуем: `world` агрегирует world_pressure,
# обратная ссылка дала бы цикл (то же решение, что у world_fire, см.
# src/world/fire/CMakeLists.txt). Символы World::at/mark_dirty приходят в
# финальный линк из `world`; тест линкует `world_pressure world`.
#
# Сборка: cmake --build build/tasks/M9-PRESSURE-02 --target world_pressure

add_library(world_pressure STATIC pressure_system.cpp)

target_include_directories(
    world_pressure
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(world_pressure PUBLIC core data neon_deps)

neon_set_warnings(world_pressure)

set_target_properties(world_pressure PROPERTIES FOLDER "modules/world")
