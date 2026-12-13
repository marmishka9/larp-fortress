# Цель sim_colony_events (M8-EVENTS-01): детерминированный генератор событий
# колонии — петиции о приёме, беженцы, торговые предложения, предупреждения о
# рейде, слухи о море — и разрешение решения Accept/Decline в приращения
# населения/репутации/еды.
#
# Зона файлов: src/sim/colony_events/** (AGENTS.md §2).
# src/sim/CMakeLists.txt подключает этот файл автоматически
# (neon_add_module_subdirs) и линкует sim_colony_events в модуль sim; отдельная
# цель позволяет собрать зону, не трогая src/sim/sim.cpp и соседние подзоны.
#
# Собирать: cmake --build build/tasks/M8-EVENTS-01 --target sim_colony_events
# Тест:     ctest --test-dir build/tasks/M8-EVENTS-01 -R colony_events
#
# Зависимости: core (FactionId, Rng, TypeId-базовые типы) и neon_deps (EnTT как
# транзитивная зависимость contracts/core.hpp). `sim` линковать нельзя: модуль
# sim сам линкует sim_colony_events через neon_add_module_subdirs — получился
# бы цикл. `data`/`economy` этой зоне не нужны: события оперируют только
# числами, идентификаторами и ключами локализации.

add_library(sim_colony_events STATIC colony_events.cpp)

target_include_directories(
    sim_colony_events
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(sim_colony_events PUBLIC core neon_deps)

neon_set_warnings(sim_colony_events)

set_target_properties(sim_colony_events PROPERTIES FOLDER "modules/sim")
