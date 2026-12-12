# Цель sim_work (M4-WORK-01): работы, назначения, стройка и переноска.
#
# Зона файлов: src/sim/work/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_work в модуль sim; отдельная цель позволяет собирать зону, не трогая
# src/sim/sim.cpp, src/sim/jobs/** и чужие зоны.
#
# Собирать: bash scripts/configure-task.sh M4-WORK-01
#           cmake --build build/tasks/M4-WORK-01 --target sim_work
#
# Зависимости:
#   * core      — базовые контрактные типы (JobId/EntityId/Vec3i);
#   * world     — World/Tile/Chunk;
#   * world_path — реализация PathSearch (заголовок контракта world.hpp);
#   * sim_jobs  — реализация JobBoard; `sim` линковать нельзя: родительский
#                 модуль сам линкует sim_work через neon_add_module_subdirs,
#                 получился бы цикл. sim_jobs — тот же контракт sim.hpp;
#   * industry  — Machine::pending_inputs()/consume() для заявок переноски.
#
# include/contracts/** доступны через PUBLIC include; src/sim/jobs/** — только
# PRIVATE, потому что job_board.hpp — внутренний служебный API доски работ.

add_library(sim_work STATIC
    stockpile.cpp
    construction.cpp
    work_system.cpp
    haul_system.cpp)

target_include_directories(
    sim_work
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts"
            "${PROJECT_SOURCE_DIR}/src/sim/jobs")

target_link_libraries(sim_work PUBLIC core world world_path sim_jobs industry)

neon_set_warnings(sim_work)

set_target_properties(sim_work PROPERTIES FOLDER "modules/sim")
