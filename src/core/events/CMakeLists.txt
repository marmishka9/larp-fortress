add_library(core_events STATIC event_bus.cpp event_journal.cpp)

target_include_directories(
    core_events
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(core_events PUBLIC neon_deps)

neon_set_warnings(core_events)

# Журнал/replay — горячий путь события (M1-EVENTS-02): приёмка требует
# 10k событий record+replay < 2 мс в Debug. Задача конфигурируется Debug
# (scripts/configure-task.sh), поэтому включаем оптимизацию только для этой
# библиотеки в Debug; Release уже собирается с -O2+. Флаг идёт после
# конфигурационных, поэтому перекрывает неявный -O0.
if(NOT MSVC)
    target_compile_options(core_events PRIVATE "$<$<CONFIG:Debug>:-O2>")
endif()

set_target_properties(core_events PROPERTIES FOLDER "modules/core")
