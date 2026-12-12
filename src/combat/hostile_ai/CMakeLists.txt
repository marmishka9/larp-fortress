# Цель combat_hostile_ai (M9-HOSTILE-AI-01): враждебный ИИ старого объекта.
#
# Зона файлов: src/combat/hostile_ai/** (AGENTS.md §2). src/combat/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# combat_hostile_ai в модуль combat; отдельная цель собирает зону, не трогая
# src/combat/combat.cpp и соседние подзоны.
#
# Собирать:
#   bash scripts/configure-task.sh M9-HOSTILE-AI-01
#   cmake --build build/tasks/M9-HOSTILE-AI-01 --target combat_hostile_ai
#
# Зависимости (по заданию):
#   * combat   — контрактные типы боя (общий контрактный слой);
#   * industry — PowerGrid и SignalNetwork (питание/сигналы объекта);
#   * world    — тайловые координаты и kTileSize* (граница пространств);
#   * core     — Tick/EntityId/Vec3i/SignalId.
# Цикл combat <-> combat_hostile_ai между STATIC-библиотеками допустим: CMake
# строит корректный порядок на финальной линковке (так же устроены
# combat/threat, combat/squad и industry/power).

add_library(combat_hostile_ai STATIC facility_ai.cpp)

target_include_directories(
    combat_hostile_ai
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(combat_hostile_ai PUBLIC combat industry world core PRIVATE neon_deps)

neon_set_warnings(combat_hostile_ai)

set_target_properties(combat_hostile_ai PROPERTIES FOLDER "modules/combat")
