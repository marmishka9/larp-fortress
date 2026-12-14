# Цель sim_animals (M31-ANIMALS-01): животные, приручение, голод и охрана.
#
# Зона файла: src/sim/animals/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_animals в модуль sim; отдельная цель позволяет собрать зону, не трогая
# src/sim/sim.cpp и соседние подзоны.
#
# Собирать:
#   bash scripts/configure-task.sh M31-ANIMALS-01
#   cmake --build build/tasks/M31-ANIMALS-01 --target sim_animals
#
# Зависимости: core (EntityId/Vec3i) и neon_deps (EnTT через core). Ссылка на
# `sim` здесь была бы циклом; межмодульных включений из src/<module>/** нет,
# animals.hpp использует только include/contracts/core.hpp.

add_library(sim_animals STATIC animals.cpp)

target_include_directories(
    sim_animals
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(sim_animals PUBLIC core PRIVATE neon_deps)

neon_set_warnings(sim_animals)

set_target_properties(sim_animals PROPERTIES FOLDER "modules/sim")
