# Цель world_gas (M9-GAS-02): газы, источники/стоки, вентиляция, утечки, hazard.
#
# Зона файла: src/world/gas/** (AGENTS.md §2). Родительский
# src/world/CMakeLists.txt подключает подкаталог через neon_add_module_subdirs()
# и линкует цель в `world`, поэтому общий файл не трогается.
#
# Зависимости: core (Vec3i, temperature_dk), data (Registry, GasDef) и
# neon_deps (EnTT из contracts/core.hpp). `world` в target_link_libraries НЕ
# линкуем: `world` агрегирует world_gas, обратная ссылка дала бы цикл (та же
# причина, что у world_fire, M9-FIRE-01). Символы World::at/mark_dirty
# приходят в финальный линк из `world`; тест линкует `world_gas world`.
#
# Собирать: cmake --build build/tasks/M9-GAS-02 --target world_gas

add_library(world_gas STATIC gas_system.cpp)

target_include_directories(
    world_gas
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(world_gas PUBLIC core data neon_deps)

neon_set_warnings(world_gas)

set_target_properties(world_gas PROPERTIES FOLDER "modules/world")
