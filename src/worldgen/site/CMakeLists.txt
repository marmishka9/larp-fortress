# Цель субмодуля «worldgen_site» (M3-GEN-01): генерация локального участка.
#
# Зона файла: src/worldgen/site/** (AGENTS.md §2). Собирать:
#   cmake --build build/tasks/M3-GEN-01 --target worldgen_site
# Родительский src/worldgen/CMakeLists.txt подключает подкаталог через
# neon_add_module_subdirs() и линкует цель в `worldgen` — общий файл не
# трогается. Генератор использует контрактный World, поэтому линкует `world`;
# межмодульных включений из src/world/** нет — только include/contracts/**.

add_library(worldgen_site STATIC site_generator.cpp)

target_include_directories(
    worldgen_site
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(worldgen_site PUBLIC neon_deps world)

neon_set_warnings(worldgen_site)

set_target_properties(worldgen_site PROPERTIES FOLDER "modules/worldgen")
