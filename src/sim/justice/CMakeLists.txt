# Цель sim_justice (M5-JUSTICE-01): преступления, следствие и приговор.
#
# Зона файлов: src/sim/justice/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_justice в модуль sim; отдельная цель позволяет собрать зону, не трогая
# src/sim/sim.cpp и другие подмодули.
#
# Собирать: cmake --build build/tasks/M5-JUSTICE-01 --target sim_justice
#
# Зависимости: только `core` (EntityId/DefId/Tick и sentinel'ы) и `neon_deps`
# (EnTT приходит через contracts/core.hpp). `sim` линковать нельзя: модуль sim
# сам линкует sim_justice через neon_add_module_subdirs — получился бы цикл.
# Чужие заголовки модулю не нужны: правосудие не лезет в ECS, предметы и граф
# отношений (AGENTS.md §2: межмодульные включения только через contracts/**).

add_library(sim_justice STATIC justice.cpp)

target_include_directories(
    sim_justice
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(sim_justice PUBLIC core neon_deps)

neon_set_warnings(sim_justice)

set_target_properties(sim_justice PROPERTIES FOLDER "modules/sim")
