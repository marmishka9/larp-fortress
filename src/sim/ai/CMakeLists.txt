# Цель sim_ai (M5-AI-01): utility AI и расписания.
#
# Зона файлов: src/sim/ai/** (AGENTS.md §2). src/sim/CMakeLists.txt подключает
# этот файл автоматически (neon_add_module_subdirs) и линкует sim_ai в модуль
# sim; отдельная цель позволяет собирать зону, не трогая src/sim/sim.cpp.
#
# Собирать:
#   bash scripts/configure-task.sh M5-AI-01
#   cmake --build build/tasks/M5-AI-01 --target sim_ai
#
# Зависимости:
#   * sim_needs — need_value/NeedRates (src/sim/needs/**);
#   * sim_relations — RelationshipGraph (src/sim/relations/**);
#   * world_path — PathService (src/world/path/**);
#   * core — Rng/Tick/EntityId;
#   * sim — модуль sim: через него доступна реализация JobBoard (sim_jobs).
#     sim_ai линкует sim, а neon_add_module_subdirs линкует sim_ai в sim;
#     CMake допускает циклы между STATIC-библиотеками (строит корректный
#     порядок на финальной линковке), поэтому это не ошибка конфигурации.
#
# Приватные include-пути подзоны: job_board.hpp и relationship_graph.hpp не
# экспортируются их целями, поэтому пути добавлены явно. needs/mood и
# path_service экспортируются PUBLIC-заголовками своих целей, но перечислены
# явно, чтобы сборка не зависела от транзитивных include-путей.

add_library(sim_ai STATIC
    utility_ai.cpp
    schedule.cpp)

target_include_directories(
    sim_ai
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts"
            "${PROJECT_SOURCE_DIR}/src/sim/needs"
            "${PROJECT_SOURCE_DIR}/src/sim/mood"
            "${PROJECT_SOURCE_DIR}/src/sim/jobs"
            "${PROJECT_SOURCE_DIR}/src/sim/relations")

target_link_libraries(
    sim_ai
    PUBLIC sim_jobs sim_needs sim_relations world_path core
    PRIVATE neon_deps)

neon_set_warnings(sim_ai)

set_target_properties(sim_ai PROPERTIES FOLDER "modules/sim")
