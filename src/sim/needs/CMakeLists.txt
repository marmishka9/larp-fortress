# Цель sim_needs (M5-NEEDS-01/02): потребности, настроение, стресс и эффекты
# дефицита.
#
# Зона файлов: src/sim/needs/**, src/sim/mood/** (AGENTS.md §2).
# src/sim/CMakeLists.txt подключает этот файл автоматически
# (neon_add_module_subdirs) и линкует sim_needs в модуль sim; отдельная цель
# позволяет собрать зону, не трогая src/sim/sim.cpp и src/sim/jobs/**.
#
# Собирать: cmake --build build/tasks/M5-NEEDS-01 --target sim_needs
#
# Зависимости: core и data (базовые типы и дефы Contract/CreatureDef/NeedRate).
# `sim` линковать нельзя: модуль sim сам линкует sim_needs через
# neon_add_module_subdirs, получился бы цикл. Заголовки sim.hpp доступны через
# include/contracts/**.
#
# mood.cpp живёт в src/sim/mood/** (своя подзона задачи) и собирается в эту же
# цель: needs и mood делят один бюджет и один контракт sim.hpp.

add_library(sim_needs STATIC needs.cpp need_effects.cpp
                              "${PROJECT_SOURCE_DIR}/src/sim/mood/mood.cpp")

target_include_directories(
    sim_needs
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
           "${CMAKE_CURRENT_SOURCE_DIR}"
           "${PROJECT_SOURCE_DIR}/src/sim/mood"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(sim_needs PUBLIC core data neon_deps)

neon_set_warnings(sim_needs)

set_target_properties(sim_needs PROPERTIES FOLDER "modules/sim")
