# Цель субмодуля «worldgen_legends» (M8-LEGENDS-01): легенды-lite.
#
# Зона файла: src/worldgen/legends/** (AGENTS.md §2). Собирать:
#   cmake --build build/tasks/M8-LEGENDS-01 --target worldgen_legends
# Подключается автоматически через neon_add_module_subdirs() из
# src/worldgen/CMakeLists.txt. Вход — HistoryResult из src/worldgen/history
# (тот же модуль worldgen, не межмодульное включение) и контрактный FactionId.
# Сторонних зависимостей нет.

add_library(worldgen_legends STATIC legends.cpp)

target_include_directories(
    worldgen_legends
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/worldgen/history"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(worldgen_legends PUBLIC neon_deps worldgen_history)

neon_set_warnings(worldgen_legends)

set_target_properties(worldgen_legends PROPERTIES FOLDER "modules/worldgen")
