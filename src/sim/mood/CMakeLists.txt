# Цель sim_mood (M5-MOOD-02): психические срывы (тип, триггеры, длительность,
# восстановление).
#
# Зона файлов: src/sim/mood/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_mood в модуль sim; отдельная цель позволяет собрать зону, не трогая
# src/sim/sim.cpp и соседние подзоны.
#
# Собирать: cmake --build build/tasks/M5-MOOD-02 --target sim_mood
#
# mood.cpp (мысли/стресс, M5-NEEDS-01) уже собирается в sim_needs из
# src/sim/needs/CMakeLists.txt. Здесь он НЕ перекомпилируется: иначе при
# линковке модуля sim получились бы дубли символов. sim_mood добавляет
# breaks.cpp и thoughts.cpp (M30-MOOD-02, затухание/доминанта/сводка) и не
# требует реализаций mood.cpp: ThoughtBuffer читается через публичные поля,
# а Mood/Needs/Thought приходят из замороженного контракта
# include/contracts/sim.hpp.
#
# Тесты зоны — tests/sim/mood/** (цель sim_mood_tests).

add_library(sim_mood STATIC breaks.cpp thoughts.cpp)

target_include_directories(
    sim_mood
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
           "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

# core.hpp (EntityId) требует EnTT, который приходит через neon_deps.
target_link_libraries(sim_mood PUBLIC neon_deps)

neon_set_warnings(sim_mood)

set_target_properties(sim_mood PROPERTIES FOLDER "modules/sim")
