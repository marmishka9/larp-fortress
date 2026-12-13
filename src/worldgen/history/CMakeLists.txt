# Цель субмодуля «worldgen_history» (M8-HIST-01, M8-HISTORY-03): история-lite
# с именами, династиями и деталями войн.
#
# Зона файла: src/worldgen/history/** (AGENTS.md §2). Собирать:
#   cmake --build build/tasks/M8-HIST-01 --target worldgen_history
# Подключается автоматически через neon_add_module_subdirs() из
# src/worldgen/CMakeLists.txt. Работает только с контрактными типами
# include/contracts/worldgen.hpp (+ core.hpp): WorldMap/WorldCell/HistoryEvent.
# Межмодульных включений из src/<module>/** нет, сторонних зависимостей нет.

add_library(worldgen_history STATIC history.cpp)

target_include_directories(
    worldgen_history
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts"
            "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(worldgen_history PUBLIC neon_deps)

neon_set_warnings(worldgen_history)

set_target_properties(worldgen_history PROPERTIES FOLDER "modules/worldgen")
