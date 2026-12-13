# Цель субмодуля «combat_threat» (M7-THREAT-02): угрозы и рейды.
#
# Зона файлов: src/combat/threat/** (AGENTS.md §2). src/combat/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# combat_threat в модуль combat; отдельная цель позволяет собрать зону, не
# трогая src/combat/combat.cpp и соседние подзоны.
#
# Собирать:
#   bash scripts/configure-task.sh M7-THREAT-02
#   cmake --build build/tasks/M7-THREAT-02 --target combat_threat
#
# Зависимости (по заданию):
#   * combat — контрактные типы боя (волны стыкуются с отрядами/снарядами);
#   * world — Vec3i/World и kTileSize* (координаты спавна и целей);
#   * world_path — PathService (будущие заявки волн на путь к цели);
#   * sim_jobs — доска работ (будущие работы «оборона/тушение/ремонт»);
#   * core — Rng/Tick/EntityId и базовые контрактные типы;
#   * data — реестр дефов (фракции/существа для будущей привязки волн).
# Цикл combat <-> combat_threat между STATIC-библиотеками допустим: CMake
# строит корректный порядок на финальной линковке (так же устроены
# combat/squad и sim/sim_jobs).

add_library(combat_threat STATIC threat.cpp)

target_include_directories(
    combat_threat
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(
    combat_threat
    PUBLIC combat world world_path sim_jobs core data
    PRIVATE neon_deps)

neon_set_warnings(combat_threat)

set_target_properties(combat_threat PROPERTIES FOLDER "modules/combat")
