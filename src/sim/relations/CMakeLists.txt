# Цель sim_relations (M5-REL-01): разреженный граф отношений по
# contracts/entities.hpp (Relationship).
#
# Зона файла: src/sim/relations/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_relations в модуль sim; отдельная цель позволяет собирать зону, не трогая
# src/sim/sim.cpp.
#
# Собирать: cmake --build build/tasks/M5-REL-01 --target sim_relations
# Видимые заголовки: include/contracts/** и EnTT (neon_deps). Ссылка на `sim`
# здесь была бы циклом (sim уже линкует sim_relations), а нужен модулю только
# `core` (EntityId/Clock) и контрактные заголовки.

add_library(sim_relations STATIC relationship_graph.cpp)

target_include_directories(
    sim_relations
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(sim_relations PUBLIC core neon_deps)

neon_set_warnings(sim_relations)

set_target_properties(sim_relations PROPERTIES FOLDER "modules/sim")
