# Цель sim_jobs (M4-JOBS-01): реализация JobBoard по контракту sim.hpp.
#
# Зона файла: src/sim/jobs/** (AGENTS.md §2). src/sim/CMakeLists.txt подключает
# этот файл автоматически (neon_add_module_subdirs) и линкует sim_jobs в модуль
# sim; отдельная цель позволяет собирать зону, не трогая src/sim/sim.cpp.
#
# Собирать: cmake --build build/tasks/M4-JOBS-01 --target sim_jobs
# Видимые заголовки: include/contracts/** и EnTT (neon_deps). `core` нужен
# доске как базовая библиотека модулей (JobId/EntityId из contracts/core.hpp).

add_library(sim_jobs STATIC job_board.cpp)

target_include_directories(
    sim_jobs
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(sim_jobs PUBLIC core neon_deps)

neon_set_warnings(sim_jobs)

set_target_properties(sim_jobs PROPERTIES FOLDER "modules/sim")
