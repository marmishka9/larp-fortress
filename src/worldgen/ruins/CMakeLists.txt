# Цель субмодуля «worldgen_ruins» (M9-RUINS-01): подземные руины.
#
# Зона файла: src/worldgen/ruins/** (AGENTS.md §2). Собирать:
#   cmake --build build/tasks/M9-RUINS-01 --target worldgen_ruins
# Подключается автоматически через neon_add_module_subdirs() из
# src/worldgen/CMakeLists.txt. Работает поверх участка от worldgen_site
# (генератор руин сам участок не создаёт), использует контрактный World и
# модули core/data; межмодульных включений из src/<module>/** нет — только
# include/contracts/**.

add_library(worldgen_ruins STATIC ruins_generator.cpp)

target_include_directories(
    worldgen_ruins
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(worldgen_ruins PUBLIC neon_deps worldgen_site world core data)

neon_set_warnings(worldgen_ruins)

set_target_properties(worldgen_ruins PROPERTIES FOLDER "modules/worldgen")
