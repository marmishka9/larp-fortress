# Цель world_radiation (M9-RADIATION-01): радиация, заражение, дозы жителей.
#
# Зона файла: src/world/radiation/** (AGENTS.md §2). Родительский
# src/world/CMakeLists.txt подключает подкаталог через neon_add_module_subdirs()
# и линкует цель в `world`, поэтому общий файл не трогается.
#
# Зависимости: core (Vec3i, EntityId, Rng-совместимые типы), data (Registry,
# MaterialDef::radioactivity_bq_kg/плотность), entities (Health/Condition из
# contracts/entities.hpp) и neon_deps (EnTT). `world` в target_link_libraries
# НЕ линкуем: `world` агрегирует world_radiation, обратная ссылка дала бы цикл
# (правило cmake/NeonDepthsModule.cmake; та же причина, что у world_fire,
# world_gas, world_tile и world_path). Символы World::at/mark_dirty приходят в
# финальный линк из `world`; тест линкует `world_radiation world`.
#
# Собирать: cmake --build build/tasks/M9-RADIATION-01 --target world_radiation

add_library(world_radiation STATIC radiation_system.cpp)

target_include_directories(
    world_radiation
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(world_radiation PUBLIC core data neon_deps)

neon_set_warnings(world_radiation)

set_target_properties(world_radiation PROPERTIES FOLDER "modules/world")
