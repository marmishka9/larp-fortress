# Цель sim_skills (M5-SKILLS-01): навыки и опыт жителя.
#
# Зона файлов: src/sim/skills/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_skills в модуль sim; отдельная цель позволяет собрать зону, не трогая
# src/sim/sim.cpp, needs/ai/work.
#
# Собирать: cmake --build build/tasks/M5-SKILLS-01 --target sim_skills
#
# Зависимости по заданию: sim, core, data. sim нужен как родительский модуль,
# core — SkillId/базовые типы, data — SkillDef/Registry для configure().
# Цикл sim <-> sim_skills допустим только для STATIC-библиотек (CMake
# поддерживает сильно связные компоненты статических целей); sim сам линкует
# sim_skills через neon_add_module_subdirs.

add_library(sim_skills STATIC skills.cpp)

target_include_directories(
    sim_skills
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(sim_skills PUBLIC core data)

neon_set_warnings(sim_skills)

set_target_properties(sim_skills PROPERTIES FOLDER "modules/sim")
