# Цель sim_culture (M31-CULTURE-01): места культуры, бонусы дня и праздники.
#
# Зона файлов: src/sim/culture/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_culture в модуль sim; отдельная цель позволяет собрать зону, не трогая
# src/sim/sim.cpp и соседние подмодули.
#
# Собирать:
#   bash scripts/configure-task.sh M31-CULTURE-01
#   cmake --build build/tasks/M31-CULTURE-01 --target sim_culture
#
# Зависимости: core (Vec3i/Rng и контрактные типы) и neon_deps (EnTT приходит
# транзитивно через core.hpp). Ссылка на родительский `sim` была бы циклом;
# межмодульных включений из src/<module>/** нет — только include/contracts/**.

add_library(sim_culture STATIC culture.cpp)

target_include_directories(
    sim_culture
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(sim_culture PUBLIC core neon_deps)

neon_set_warnings(sim_culture)

set_target_properties(sim_culture PROPERTIES FOLDER "modules/sim")
