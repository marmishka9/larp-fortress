# Цель world_fire (M9-FIRE-01): огонь, дым и тепло на тайлах.
#
# Зона файла: src/world/fire/** (AGENTS.md §2). Родительский
# src/world/CMakeLists.txt подключает подкаталог через neon_add_module_subdirs()
# и линкует цель в `world`, поэтому общий файл не трогается.
#
# Зависимости: core (Rng, temperature_dk, EventId не нужен) и data (Registry,
# MaterialDef::ignition_k). `world` в target_link_libraries НЕ линкуем: `world`
# агрегирует world_fire, обратная ссылка дала бы цикл (та же причина, что у
# industry_mining, см. M6-MINING-01). Символы World::at/mark_dirty приходят в
# финальный линк из `world`; тест линкует `world_fire world`.
#
# Собирать: cmake --build build/tasks/M9-FIRE-01 --target world_fire

add_library(world_fire STATIC fire_system.cpp)

target_include_directories(
    world_fire
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(world_fire PUBLIC core data neon_deps)

neon_set_warnings(world_fire)

set_target_properties(world_fire PROPERTIES FOLDER "modules/world")
