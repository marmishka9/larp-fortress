# Цель combat_damage (M7-DAMAGE-01): броня, пробитие и применение ран.
#
# Зона файла: src/combat/damage/** (AGENTS.md §2). src/combat/CMakeLists.txt
# подключает файл автоматически (neon_add_module_subdirs) и линкует
# combat_damage в модуль combat, поэтому отдельная цель собирает зону, не
# трогая src/combat/combat.cpp и соседние подзоны.
#
# Собирать:
#   bash scripts/configure-task.sh M7-DAMAGE-01
#   cmake --build build/tasks/M7-DAMAGE-01 --target combat_damage
#
# Зависимости:
#   * combat   — контрактные типы боя (DamageEvent/WoundType);
#   * entities — Body/Health/Wound/BodyPart (contracts/entities.hpp);
#   * data     — MaterialDef::hardness через Registry (borrowed view);
#   * core     — базовые типы, Tick, Rng.
#
# entities_body в списке по заданию: символы самой combat_damage его не
# требуют (health_system.hpp — чужая зона, межмодульные включения src/**
# запрещены), но цель PUBLIC-линкует его, чтобы тесты зоны собирали Body из
# BodyPlanDef через body_factory без ручного дублирования зависимостей.
# Цикл combat <-> combat_damage для STATIC-библиотек допустим (см.
# src/combat/squad/CMakeLists.txt).

add_library(combat_damage STATIC armor.cpp damage_system.cpp)

target_include_directories(
    combat_damage
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(combat_damage PUBLIC combat entities entities_body core data PRIVATE neon_deps)

neon_set_warnings(combat_damage)

set_target_properties(combat_damage PROPERTIES FOLDER "modules/combat")
