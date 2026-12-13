# Цель combat_melee (M7-MELEE-01): достижимость, попадание, парирование,
# уклонение и создание раны.
#
# Зона файла: src/combat/melee/** (AGENTS.md §2). src/combat/CMakeLists.txt
# подключает файл автоматически (neon_add_module_subdirs) и линкует
# combat_melee в модуль combat, поэтому отдельная цель собирает зону, не
# трогая src/combat/combat.cpp и соседние подзоны.
#
# Собирать:
#   bash scripts/configure-task.sh M7-MELEE-01
#   cmake --build build/tasks/M7-MELEE-01 --target combat_melee
#
# Зависимости:
#   * core     — EntityId, Rng (детерминированный seed на атаку);
#   * entities — Body/BodyPart/Health/Wound (contracts/entities.hpp);
#   * data     — WoundType (header-only enum), символов не требует, поэтому
#                цель data не линкуется.
#
# combat.hpp нужен только как контрактная документация: MeleeAttack — тип
# зоны, а WoundType приходит из data.hpp. Родительский модуль combat не
# линкуется, чтобы не создавать цикл (cmake/NeonDepthsModule.cmake).

add_library(combat_melee STATIC melee.cpp)

target_include_directories(
    combat_melee
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(combat_melee PUBLIC core entities PRIVATE neon_deps)

neon_set_warnings(combat_melee)

set_target_properties(combat_melee PROPERTIES FOLDER "modules/combat")
