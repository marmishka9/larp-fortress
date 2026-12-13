# Цель субмодуля «combat_squad» (M7-SQUAD-01/02): отряды и приказы.
#
# Зона файлов: src/combat/squad/** (AGENTS.md §2). src/combat/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# combat_squad в модуль combat; отдельная цель позволяет собрать зону, не
# трогая src/combat/combat.cpp и соседние подзоны.
#
# Собирать:
#   bash scripts/configure-task.sh M7-SQUAD-01
#   cmake --build build/tasks/M7-SQUAD-01 --target combat_squad
#
# Зависимости (по заданию):
#   * combat — контрактные типы боя (SquadOrder/Squad);
#   * entities — EntityId/Position-типы, с которыми работает выдача целей;
#   * world — Vec3i/World и kTileSize*;
#   * world_path — PathService (цель субмодуля world, оставлена в списке
#     задания для будущих заявок на путь);
#   * core — Tick/EntityId/базовые типы.
# Цикл combat <-> combat_squad между STATIC-библиотеками допустим: CMake
# строит корректный порядок на финальной линковке (так же устроен sim/sim_ai).

add_library(combat_squad STATIC squad.cpp)

target_include_directories(
    combat_squad
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(
    combat_squad
    PUBLIC combat entities world world_path core
    PRIVATE neon_deps)

neon_set_warnings(combat_squad)

set_target_properties(combat_squad PROPERTIES FOLDER "modules/combat")
