# Цель sim_family (M5-FAMILY-01): пары, брак, редкая беременность, дети.
#
# Зона файлов: src/sim/family/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_family в модуль sim; отдельная цель позволяет собрать зону, не трогая
# src/sim/sim.cpp, needs/ai/work.
#
# Собирать:
#   bash scripts/configure-task.sh M5-FAMILY-01
#   cmake --build build/tasks/M5-FAMILY-01 --target sim_family
#
# Зависимости:
#   * sim_relations — RelationshipGraph, мнение друг о друге (M5-REL-01/02).
#     Заголовок — внутренний API модуля sim для социальных подсистем;
#     его цель не экспортирует include-путь, поэтому путь добавлен явно.
#   * sim_skills — SkillSystem ребёнка (M5-SKILLS-01); своя таксономия навыков
#     не дублируется, путь к приватному заголовку добавлен явно.
#   * core — EntityId/Tick/Rng.
# CMake разрешает ссылку на цель, объявленную позже в дереве (соседние подзоны
# sim подключаются по алфавиту: family раньше relations/skills; тот же приём
# использует worldgen_ruins -> worldgen_site). Цикла нет: подцель не линкует
# родительский `sim` (AGENTS.md §2, NeonDepthsModule.cmake).

add_library(sim_family STATIC family.cpp)

# family.hpp — публичный заголовок подзоны и включает relationship_graph.hpp и
# skills.hpp, поэтому их пути PUBLIC: тесты и будущие потребители компилируют
# заголовок без ручного перечисления путей.
target_include_directories(
    sim_family
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
           "${PROJECT_SOURCE_DIR}/src/sim/relations"
           "${PROJECT_SOURCE_DIR}/src/sim/skills"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(sim_family PUBLIC core sim_relations sim_skills PRIVATE neon_deps)

neon_set_warnings(sim_family)

set_target_properties(sim_family PROPERTIES FOLDER "modules/sim")
