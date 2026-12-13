# Цель sim_schedule (M5-SCHEDULE-01): суточные расписания, смены и сезонная
# поправка.
#
# Зона файлов: src/sim/schedule/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_schedule в модуль sim; отдельная цель позволяет собирать зону, не трогая
# src/sim/sim.cpp, src/sim/ai/** и чужие зоны.
#
# Собирать:
#   bash scripts/configure-task.sh M5-SCHEDULE-01
#   cmake --build build/tasks/M5-SCHEDULE-01 --target sim_schedule
#
# Зависимости:
#   * data — SeasonFlag/SeasonMask (сезонная поправка);
#   * core — базовые контрактные типы, на которые опирается data.hpp.
# `sim` линковать нельзя: родительский модуль сам линкует sim_schedule через
# neon_add_module_subdirs, получился бы цикл.
#
# Заголовок называется schedule_types.hpp, а не schedule.hpp: sim_ai
# экспортирует свой schedule.hpp, и два одинаковых имени в общем include-пути
# модуля sim дали бы неоднозначность. Типы живут в namespace nd::schedule по
# той же причине (см. комментарий в schedule_types.hpp).

add_library(sim_schedule STATIC schedule.cpp)

target_include_directories(
    sim_schedule
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(sim_schedule PUBLIC core data neon_deps)

neon_set_warnings(sim_schedule)

set_target_properties(sim_schedule PROPERTIES FOLDER "modules/sim")
